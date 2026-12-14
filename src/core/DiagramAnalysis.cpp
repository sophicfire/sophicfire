// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41D (docs/commands/diagram.md, section 10): analysis results drawn in the diagram grammar. See DiagramAnalysis.h.
#include "core/DiagramAnalysis.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "core/Meshing.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeGraph.h"

namespace dn {

namespace {

struct AnalysisStyleText {
    const char* name;
    const char* text;
};
const AnalysisStyleText kAnalysisTexts[] = {
#include "core/DiagramAnalysisStylesData.inc"
};

const char* const kMarker = "sophicfire_diagram_layer";

// ---------------------------------------------------------------- style

DiagramLine lineOf(const json::Value* v, const DiagramStyle& st, DiagramLine d)
{
    if (!v || !v->isObject()) return d;
    if (const auto* c = v->get("color"); c && c->isString()) d.color = st.color(c->s);
    d.width = v->num("width", d.width);
    d.opacity = v->num("opacity", d.opacity);
    if (const auto* a = v->get("dash"); a && a->isArray()) {
        d.dash.clear();
        for (const auto& x : a->items)
            if (x.isNumber()) d.dash.push_back(x.n);
    }
    d.round = v->flag("round", d.round);
    return d;
}

std::vector<DiagramColor> colorsOf(const json::Value* v, const DiagramStyle& st, std::vector<DiagramColor> d)
{
    if (!v || !v->isArray()) return d;
    std::vector<DiagramColor> out;
    for (const auto& x : v->items)
        if (x.isString()) out.push_back(st.color(x.s));
    return out.size() >= 2 ? out : d;
}

AnalysisStyle defaults(const DiagramStyle& st)
{
    AnalysisStyle a;
    a.rule = DiagramLine{st.color("line"), 0.6, {}, 1, false};
    a.keyColor = st.color("ink2");
    a.scaleBar = DiagramLine{st.color("ink"), 0.8, {}, 1, false};
    a.northColor = st.color("ink");
    a.shadowFill = DiagramColor{222, 223, 217};
    a.shadowEdge = DiagramLine{DiagramColor{185, 187, 180}, 0.5, {}, 1, false};
    a.sunPath = DiagramLine{st.color("sun"), 1.0, {}, 0.95, true};
    a.horizon = DiagramLine{st.color("ink2"), 0.5, {1.2, 2.8}, 0.6, false};
    for (const char* h : {"#f8efcd", "#f6e3a6", "#f2d27c", "#ecbd52", "#e4a82c"}) a.rampSun.push_back(DiagramColor::parse(h));
    for (const char* h : {"#ffffff", "#e9eef3", "#d4dde7", "#b9c7d6", "#98abc0"}) a.rampAir.push_back(DiagramColor::parse(h));
    a.windColor = DiagramColor::parse("#5d7286");
    a.seen = DiagramLine{st.color("ink"), 0.55, {}, 0.75, true};
    a.blocked = DiagramLine{st.color("op"), 0.8, {2.4, 2.2}, 0.9, true};
    for (const char* h : {"#2c39c9", "#1e9be0", "#2fcf7a", "#e8e23a", "#f08a24", "#d8262a"}) a.heatRamp.push_back(DiagramColor::parse(h));
    a.heatMeshLine = DiagramLine{DiagramColor{32, 32, 32}, 0.25, {}, 0.5, false};
    a.sunPathHidden = DiagramLine{st.color("sun"), 0.6, {1.4, 2.2}, 0.55, true};
    return a;
}

DiagramColor mix(const DiagramColor& a, const DiagramColor& b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    auto c = [&](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
    return DiagramColor{c(a.r, b.r), c(a.g, b.g), c(a.b, b.b)};
}

DiagramColor rampAt(const std::vector<DiagramColor>& ramp, double t)
{
    if (ramp.empty()) return {};
    if (ramp.size() == 1) return ramp[0];
    t = std::clamp(t, 0.0, 1.0) * double(ramp.size() - 1);
    const size_t i = std::min(ramp.size() - 2, size_t(t));
    return mix(ramp[i], ramp[i + 1], t - double(i));
}

// The ramp's colour for band k of n (the ramp is resampled when it has another number of colours).
DiagramColor bandColor(const std::vector<DiagramColor>& ramp, int k, int n)
{
    if (int(ramp.size()) == n) return ramp[size_t(k)];
    return rampAt(ramp, n > 1 ? double(k) / double(n - 1) : 0);
}

// ---------------------------------------------------------------- items

DiagramItem lineItem(const std::vector<ON_2dPoint>& pts, const DiagramLine& l, const std::string& layer, const std::string& role)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Polyline;
    it.layer = layer;
    it.role = role;
    it.rings = {pts};
    it.stroke = true;
    it.strokeColor = l.color;
    it.strokeOpacity = l.opacity;
    it.width = l.width;
    it.dash = l.dash;
    it.round = l.round;
    return it;
}

DiagramItem fillItem(std::vector<std::vector<ON_2dPoint>> rings, const DiagramColor& c, double opacity, const std::string& layer,
                     const std::string& role)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Polygon;
    it.layer = layer;
    it.role = role;
    it.rings = std::move(rings);
    it.fill = true;
    it.fillColor = c;
    it.fillOpacity = opacity;
    return it;
}

DiagramItem circleItem(const ON_2dPoint& c, double r, const DiagramColor* fill, const DiagramLine* stroke, const std::string& layer,
                       const std::string& role)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Circle;
    it.layer = layer;
    it.role = role;
    it.center = c;
    it.radius = r;
    if (fill) it.fill = true, it.fillColor = *fill;
    if (stroke) it.stroke = true, it.strokeColor = stroke->color, it.width = stroke->width, it.strokeOpacity = stroke->opacity;
    return it;
}

DiagramItem textAt(const std::string& s, double x, double y, double size, double weight, const DiagramColor& c, const std::string& layer,
                   double spacing = 0, bool end = false)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Text;
    it.layer = layer;
    it.text = s;
    it.center = ON_2dPoint(x, y);
    it.size = size;
    it.weight = weight;
    it.letterSpacing = spacing * size;
    it.fill = true;
    it.fillColor = c;
    it.anchorEnd = end;
    return it;
}

double textWidth(const DiagramItem& t)
{
    const ON_BoundingBox b = t.box();
    return b.IsValid() ? b.m_max.x - b.m_min.x : 0;
}

std::vector<ON_2dPoint> arrowShape(const ON_2dPoint& a, const ON_2dPoint& b, double w, double headLength, double headWidth)
{
    ON_2dVector d = b - a;
    const double L = d.Length();
    if (L < 1e-9) return {};
    d = d / L;
    const ON_2dVector n(-d.y, d.x);
    const double hl = std::min(headLength, 0.75 * L), hw = headWidth;
    const ON_2dPoint e = b - d * hl;
    return {a + n * w, e + n * w, e + n * hw, b, e - n * hw, e - n * w, a - n * w};
}

std::string fmt(double v)
{
    char b[32];
    const double a = std::fabs(v);
    if (a >= 100 || std::fabs(v - std::round(v)) < 1e-9) std::snprintf(b, sizeof b, "%.0f", v);
    else if (a >= 10) std::snprintf(b, sizeof b, "%.1f", v);
    else std::snprintf(b, sizeof b, "%.1f", v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

double niceStep(double raw)
{
    if (!(raw > 0) || !std::isfinite(raw)) return 1;
    const double p = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / p;
    const double m = f < 1.5 ? 1 : f < 2.25 ? 2 : f < 3.5 ? 2.5 : f < 7.5 ? 5 : 10;
    return m * p;
}

// ---------------------------------------------------------------- grids and contours

struct Grid {
    int nx = 0, ny = 0;               // nodes, the padded border included
    std::vector<double> X, Y, v;      // node coordinates; values (row after row)
    double cell = 1;
    double at(int i, int j) const { return v[size_t(j) * size_t(nx) + size_t(i)]; }
};

const double kOutside = -1e30;

// Scattered values on a regular grid over the box: averaged per cell, holes (under buildings, past the data) filled from
// their neighbours, softened once; a border row of "nothing" closes every contour along the box's edge.
Grid rasterize(const std::vector<ON_3dPoint>& pts, const std::vector<double>& vals, const ON_BoundingBox& box, double cell, int blur,
               std::vector<double>* raw = nullptr, int* rawNx = nullptr, int* rawNy = nullptr)
{
    Grid g;
    const double W = box.m_max.x - box.m_min.x, H = box.m_max.y - box.m_min.y;
    if (!(W > 0) || !(H > 0) || pts.empty()) return g;
    if (!(cell > 0)) {
        size_t in = 0;  // the points inside: their spacing is the cell
        for (const auto& p : pts) in += p.x >= box.m_min.x && p.x <= box.m_max.x && p.y >= box.m_min.y && p.y <= box.m_max.y;
        if (!in) return g;
        cell = std::sqrt(W * H / double(in));
    }
    cell = std::max(cell, std::max(W, H) / 400);
    const int nx = std::max(2, int(std::lround(W / cell))), ny = std::max(2, int(std::lround(H / cell)));
    const double cx = W / nx, cy = H / ny;
    std::vector<double> sum(size_t(nx * ny), 0);
    std::vector<int> cnt(size_t(nx * ny), 0);
    for (size_t k = 0; k < pts.size() && k < vals.size(); ++k) {
        if (!std::isfinite(vals[k])) continue;
        const int i = int(std::floor((pts[k].x - box.m_min.x) / cx)), j = int(std::floor((pts[k].y - box.m_min.y) / cy));
        if (i < 0 || j < 0 || i >= nx || j >= ny) continue;
        sum[size_t(j * nx + i)] += vals[k];
        ++cnt[size_t(j * nx + i)];
    }
    std::vector<double> f(size_t(nx * ny), 0);
    std::vector<char> known(size_t(nx * ny), 0);
    size_t nKnown = 0;
    for (size_t k = 0; k < f.size(); ++k)
        if (cnt[k]) f[k] = sum[k] / cnt[k], known[k] = 1, ++nKnown;
    if (!nKnown) return g;
    // Fill holes ring by ring from known neighbours.
    for (int pass = 0; pass < nx + ny && nKnown < f.size(); ++pass) {
        std::vector<std::pair<size_t, double>> add;
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const size_t k = size_t(j * nx + i);
                if (known[k]) continue;
                double s = 0;
                int n = 0;
                for (const auto& [di, dj] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}}) {
                    const int a = i + di, b = j + dj;
                    if (a < 0 || b < 0 || a >= nx || b >= ny) continue;
                    const size_t q = size_t(b * nx + a);
                    if (known[q]) s += f[q], ++n;
                }
                if (n) add.push_back({k, s / n});
            }
        if (add.empty()) break;
        for (const auto& [k, x] : add) f[k] = x, known[k] = 1, ++nKnown;
    }
    if (raw) *raw = f, *rawNx = nx, *rawNy = ny;  // as computed (holes filled), not softened
    for (int pass = 0; pass < blur; ++pass) {
        std::vector<double> s2(f.size());
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                double s = 0, w = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        const int a = i + di, b = j + dj;
                        if (a < 0 || b < 0 || a >= nx || b >= ny) continue;
                        const double ww = (di ? 1 : 2) * (dj ? 1 : 2);
                        s += ww * f[size_t(b * nx + a)], w += ww;
                    }
                s2[size_t(j * nx + i)] = s / w;
            }
        f.swap(s2);
    }
    g.nx = nx + 2, g.ny = ny + 2;
    g.cell = std::min(cx, cy);
    g.X.resize(size_t(g.nx)), g.Y.resize(size_t(g.ny));
    g.X[0] = box.m_min.x, g.X[size_t(g.nx - 1)] = box.m_max.x;
    for (int i = 1; i <= nx; ++i) g.X[size_t(i)] = box.m_min.x + (i - 0.5) * cx;
    g.Y[0] = box.m_min.y, g.Y[size_t(g.ny - 1)] = box.m_max.y;
    for (int j = 1; j <= ny; ++j) g.Y[size_t(j)] = box.m_min.y + (j - 0.5) * cy;
    g.v.assign(size_t(g.nx * g.ny), kOutside);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) g.v[size_t((j + 1) * g.nx + i + 1)] = f[size_t(j * nx + i)];
    return g;
}

// Marching squares: the rings bounding where the grid is >= level (closed: the grid's border is below every level).
std::vector<std::vector<ON_2dPoint>> superlevel(const Grid& g, double level)
{
    std::vector<std::vector<ON_2dPoint>> rings;
    if (g.nx < 2 || g.ny < 2) return rings;
    const long long NX = g.nx;
    auto H = [&](int i, int j) { return (j * NX + i) * 2; };
    auto V = [&](int i, int j) { return (j * NX + i) * 2 + 1; };
    std::unordered_map<long long, ON_2dPoint> where;
    std::unordered_map<long long, std::vector<long long>> nb;
    auto cross = [&](long long key, double xa, double ya, double va, double xb, double yb, double vb) {
        if (where.count(key)) return;
        double t = (level - va) / (vb - va);
        if (!std::isfinite(t)) t = 0.5;
        t = std::clamp(t, 0.0, 1.0);
        where[key] = ON_2dPoint(xa + (xb - xa) * t, ya + (yb - ya) * t);
    };
    auto seg = [&](long long a, long long b) {
        nb[a].push_back(b);
        nb[b].push_back(a);
    };
    for (int j = 0; j + 1 < g.ny; ++j)
        for (int i = 0; i + 1 < g.nx; ++i) {
            const double v0 = g.at(i, j), v1 = g.at(i + 1, j), v2 = g.at(i + 1, j + 1), v3 = g.at(i, j + 1);
            const int c = (v0 >= level) | (v1 >= level) << 1 | (v2 >= level) << 2 | (v3 >= level) << 3;
            if (c == 0 || c == 15) continue;
            const double x0 = g.X[size_t(i)], x1 = g.X[size_t(i + 1)], y0 = g.Y[size_t(j)], y1 = g.Y[size_t(j + 1)];
            const long long e0 = H(i, j), e1 = V(i + 1, j), e2 = H(i, j + 1), e3 = V(i, j);
            auto need = [&](long long e) {
                if (e == e0) cross(e, x0, y0, v0, x1, y0, v1);
                else if (e == e1) cross(e, x1, y0, v1, x1, y1, v2);
                else if (e == e2) cross(e, x0, y1, v3, x1, y1, v2);
                else cross(e, x0, y0, v0, x0, y1, v3);
            };
            auto s = [&](long long a, long long b) {
                need(a), need(b);
                seg(a, b);
            };
            const bool centre = (v0 > kOutside / 2 && v1 > kOutside / 2 && v2 > kOutside / 2 && v3 > kOutside / 2)
                                    ? (v0 + v1 + v2 + v3) / 4 >= level
                                    : false;
            switch (c) {
            case 1: s(e3, e0); break;
            case 2: s(e0, e1); break;
            case 3: s(e3, e1); break;
            case 4: s(e1, e2); break;
            case 5:
                if (centre) s(e0, e1), s(e2, e3);
                else s(e3, e0), s(e1, e2);
                break;
            case 6: s(e0, e2); break;
            case 7: s(e3, e2); break;
            case 8: s(e2, e3); break;
            case 9: s(e0, e2); break;
            case 10:
                if (centre) s(e3, e0), s(e1, e2);
                else s(e0, e1), s(e2, e3);
                break;
            case 11: s(e1, e2); break;
            case 12: s(e1, e3); break;
            case 13: s(e0, e1); break;
            case 14: s(e3, e0); break;
            default: break;
            }
        }
    std::set<long long> used;
    for (const auto& [start, _] : nb) {
        if (used.count(start)) continue;
        std::vector<ON_2dPoint> ring;
        long long prev = -1, cur = start;
        for (size_t guard = 0; guard < nb.size() + 2; ++guard) {
            used.insert(cur);
            ring.push_back(where[cur]);
            const auto& n = nb[cur];
            long long next = -1;
            for (long long x : n)
                if (x != prev && !used.count(x)) {
                    next = x;
                    break;
                }
            if (next < 0) break;
            prev = cur, cur = next;
        }
        if (ring.size() >= 3) rings.push_back(std::move(ring));
    }
    return rings;
}

bool onBorder(const ON_2dPoint& p, const ON_BoundingBox& b, double eps)
{
    return std::fabs(p.x - b.m_min.x) < eps || std::fabs(p.x - b.m_max.x) < eps || std::fabs(p.y - b.m_min.y) < eps ||
           std::fabs(p.y - b.m_max.y) < eps;
}

// Corner cutting (Chaikin), points on the border kept where they are.
std::vector<ON_2dPoint> soften(const std::vector<ON_2dPoint>& r, const ON_BoundingBox& b, double eps, int times)
{
    std::vector<ON_2dPoint> cur = r;
    for (int t = 0; t < times && cur.size() >= 3; ++t) {
        std::vector<ON_2dPoint> out;
        const size_t n = cur.size();
        for (size_t i = 0; i < n; ++i) {
            const ON_2dPoint &p = cur[(i + n - 1) % n], &q = cur[i], &s = cur[(i + 1) % n];
            if (onBorder(q, b, eps)) {
                out.push_back(q);
                continue;
            }
            out.push_back(ON_2dPoint(0.75 * q.x + 0.25 * p.x, 0.75 * q.y + 0.25 * p.y));
            out.push_back(ON_2dPoint(0.75 * q.x + 0.25 * s.x, 0.75 * q.y + 0.25 * s.y));
        }
        cur.swap(out);
    }
    return cur;
}

// The parts of a ring that are real contours (not along the box's border), as open runs (closed: first point repeated).
std::vector<std::vector<ON_2dPoint>> contourRuns(const std::vector<ON_2dPoint>& r, const ON_BoundingBox& b, double eps)
{
    std::vector<std::vector<ON_2dPoint>> runs;
    const size_t n = r.size();
    size_t start = n;
    for (size_t i = 0; i < n; ++i)
        if (onBorder(r[i], b, eps)) {
            start = i;
            break;
        }
    if (start == n) {
        std::vector<ON_2dPoint> c = r;
        c.push_back(r.front());
        runs.push_back(std::move(c));
        return runs;
    }
    std::vector<ON_2dPoint> cur;
    for (size_t k = 1; k <= n; ++k) {
        const ON_2dPoint& p = r[(start + k) % n];
        if (onBorder(p, b, eps)) {
            if (!cur.empty()) {
                cur.push_back(p);
                if (cur.size() >= 3) runs.push_back(cur);
            }
            cur = {p};
        } else {
            cur.push_back(p);
        }
    }
    return runs;
}

// ---------------------------------------------------------------- hits

std::vector<std::array<ON_3dPoint, 3>> trianglesOf(const std::vector<DiagramObject>& objects)
{
    std::vector<std::array<ON_3dPoint, 3>> tris;
    for (const auto& o : objects) {
        if (!o.geometry || (!o.role.empty() && o.role != "operated" && o.role.rfind("program:", 0) != 0)) continue;
        auto addMesh = [&](const std::vector<ON_3dPoint>& v, const std::vector<std::array<int, 4>>& f) {
            for (const auto& q : f) {
                tris.push_back({v[size_t(q[0])], v[size_t(q[1])], v[size_t(q[2])]});
                if (q[2] != q[3]) tris.push_back({v[size_t(q[0])], v[size_t(q[2])], v[size_t(q[3])]});
            }
        };
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) {
            const DisplayMesh dm = meshBrep(*b);
            std::vector<std::array<int, 4>> f;
            for (const auto& q : dm.faces) f.push_back({q[0], q[1], q[2], q[3]});
            addMesh(dm.vertices, f);
        } else if (const auto* e = ON_Extrusion::Cast(o.geometry.get())) {
            std::unique_ptr<ON_Brep> bb(e->BrepForm());
            if (bb) {
                const DisplayMesh dm = meshBrep(*bb);
                std::vector<std::array<int, 4>> f;
                for (const auto& q : dm.faces) f.push_back({q[0], q[1], q[2], q[3]});
                addMesh(dm.vertices, f);
            }
        } else if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
            std::vector<ON_3dPoint> v;
            for (int i = 0; i < m->m_V.Count(); ++i) v.push_back(ON_3dPoint(m->m_V[i]));
            std::vector<std::array<int, 4>> f;
            for (int i = 0; i < m->m_F.Count(); ++i) f.push_back({m->m_F[i].vi[0], m->m_F[i].vi[1], m->m_F[i].vi[2], m->m_F[i].vi[3]});
            addMesh(v, f);
        }
    }
    return tris;
}

}  // namespace

std::vector<std::array<ON_3dPoint, 3>> analysisTriangles(const std::vector<DiagramObject>& objects) { return trianglesOf(objects); }

ON_3dPoint analysisFirstHit(const ON_3dPoint& a, const ON_3dPoint& b, const std::vector<std::array<ON_3dPoint, 3>>& tris)
{
    const ON_3dVector d = b - a;
    double best = 2;
    for (const auto& t : tris) {
        const ON_3dVector e1 = t[1] - t[0], e2 = t[2] - t[0];
        const ON_3dVector p = ON_CrossProduct(d, e2);
        const double det = e1 * p;
        if (std::fabs(det) < 1e-14) continue;
        const ON_3dVector s = a - t[0];
        const double u = (s * p) / det;
        if (u < 0 || u > 1) continue;
        const ON_3dVector q = ON_CrossProduct(s, e1);
        const double v = (d * q) / det;
        if (v < 0 || u + v > 1) continue;
        const double tt = (e2 * q) / det;
        if (tt > 1e-6 && tt < 1 - 1e-6 && tt < best) best = tt;
    }
    return best <= 1 ? a + d * best : ON_3dPoint::UnsetPoint;
}

std::vector<double> analysisBandEdges(const std::vector<double>& values, int bands)
{
    std::vector<double> v;
    for (double x : values)
        if (std::isfinite(x)) v.push_back(x);
    bands = std::clamp(bands, 2, 9);
    if (v.empty()) return {};
    std::sort(v.begin(), v.end());
    // The range without the extreme 2 % each side, so one hot corner does not flatten the rest.
    const double lo = v[size_t(0.02 * double(v.size() - 1))], hi = v[size_t(0.98 * double(v.size() - 1))];
    if (!(hi > lo)) return {lo};
    const double step = niceStep((hi - lo) / bands);
    double first = std::ceil((lo + 0.5 * step) / step) * step;
    std::vector<double> e;
    for (int k = 0; k < bands - 1; ++k) e.push_back(first + k * step);
    // Centre the edges on the range when they run past it.
    while (e.back() > hi && e.front() - step > lo) {
        for (double& x : e) x -= step;
    }
    return e;
}

std::vector<std::vector<ON_2dPoint>> analysisSuperlevel(const std::vector<double>& grid, int nx, int ny, double x0, double y0, double dx,
                                                        double dy, double level)
{
    Grid g;
    g.nx = nx + 2, g.ny = ny + 2;
    g.X.resize(size_t(g.nx)), g.Y.resize(size_t(g.ny));
    for (int i = 0; i < g.nx; ++i) g.X[size_t(i)] = x0 + (std::clamp(i, 1, nx) - 1) * dx;
    for (int j = 0; j < g.ny; ++j) g.Y[size_t(j)] = y0 + (std::clamp(j, 1, ny) - 1) * dy;
    g.v.assign(size_t(g.nx * g.ny), kOutside);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) g.v[size_t((j + 1) * g.nx + i + 1)] = grid[size_t(j * nx + i)];
    return superlevel(g, level);
}

// ---------------------------------------------------------------- JSON

namespace {

json::Value nums(const std::vector<double>& v)
{
    json::Value a = json::Value::array();
    for (double x : v) a.push(json::Value::number(std::isfinite(x) ? std::round(x * 1e4) / 1e4 : 0));
    return a;
}
json::Value pts(const std::vector<ON_3dPoint>& p)
{
    std::vector<double> f;
    for (const auto& q : p) f.insert(f.end(), {q.x, q.y, q.z});
    return nums(f);
}
json::Value vecs(const std::vector<ON_3dVector>& p)
{
    std::vector<double> f;
    for (const auto& q : p) f.insert(f.end(), {q.x, q.y, q.z});
    return nums(f);
}
json::Value lines(const std::vector<std::vector<ON_3dPoint>>& l)
{
    json::Value a = json::Value::array();
    for (const auto& x : l) a.push(pts(x));
    return a;
}
std::vector<double> readNums(const json::Value* v)
{
    std::vector<double> o;
    if (v && v->isArray())
        for (const auto& x : v->items) o.push_back(x.isNumber() ? x.n : std::nan(""));
    return o;
}
std::vector<ON_3dPoint> readPts(const json::Value* v)
{
    const auto f = readNums(v);
    std::vector<ON_3dPoint> o;
    for (size_t i = 0; i + 2 < f.size(); i += 3) o.push_back(ON_3dPoint(f[i], f[i + 1], f[i + 2]));
    return o;
}
std::vector<std::vector<ON_3dPoint>> readLines(const json::Value* v)
{
    std::vector<std::vector<ON_3dPoint>> o;
    if (v && v->isArray())
        for (const auto& x : v->items) o.push_back(readPts(&x));
    return o;
}

}  // namespace

std::string analysisLayerJson(const AnalysisLayer& l)
{
    json::Value o = json::Value::object();
    o.set(kMarker, json::Value::number(1));
    o.set("type", json::Value::string(l.type));
    if (!l.quantity.empty()) o.set("quantity", json::Value::string(l.quantity));
    if (!l.unit.empty()) o.set("unit", json::Value::string(l.unit));
    if (!l.label.empty()) o.set("label", json::Value::string(l.label));
    if (l.sun.IsValid()) o.set("sun", vecs({l.sun}));
    if (l.centre.IsValid()) o.set("centre", pts({l.centre}));
    if (!l.lines.empty()) o.set("lines", lines(l.lines));
    if (!l.lines2.empty()) o.set("lines2", lines(l.lines2));
    if (!l.arcs.empty()) o.set("arcs", lines(l.arcs));
    if (!l.lineValues.empty()) {
        json::Value a = json::Value::array();
        for (const auto& x : l.lineValues) a.push(nums(x));
        o.set("line_values", a);
    }
    if (!l.points.empty()) o.set("points", pts(l.points));
    if (!l.hits.empty()) o.set("hits", pts(l.hits));
    if (!l.vectors.empty()) o.set("vectors", vecs(l.vectors));
    if (!l.values.empty()) o.set("values", nums(l.values));
    if (!l.ratios.empty()) o.set("ratios", nums(l.ratios));
    if (!l.thresholds.empty()) o.set("thresholds", nums(l.thresholds));
    auto ints = [](const std::vector<int>& v) {
        std::vector<double> d(v.begin(), v.end());
        return nums(d);
    };
    if (!l.owners.empty()) o.set("owners", ints(l.owners));
    if (!l.levels.empty()) o.set("levels", ints(l.levels));
    if (!l.rose.empty()) o.set("rose", nums(l.rose));
    if (!l.names.empty()) {
        json::Value a = json::Value::array();
        for (const auto& n : l.names) a.push(json::Value::string(n));
        o.set("names", a);
    }
    return json::write(o);
}

bool isAnalysisLayerText(const std::string& t)
{
    size_t i = 0;
    while (i < t.size() && std::isspace((unsigned char)t[i])) ++i;
    return t.compare(i, 2 + std::char_traits<char>::length(kMarker), std::string("{\"") + kMarker) == 0;
}

std::optional<AnalysisLayer> parseAnalysisLayer(const std::string& text, std::string* why)
{
    std::string err;
    const auto v = json::parse(text, &err);
    if (!v || !v->isObject() || !v->get(kMarker)) {
        if (why) *why = err.empty() ? "not an analysis layer" : err;
        return std::nullopt;
    }
    AnalysisLayer l;
    l.type = v->str("type");
    l.quantity = v->str("quantity");
    l.unit = v->str("unit");
    l.label = v->str("label");
    if (const auto s = readPts(v->get("sun")); !s.empty()) l.sun = ON_3dVector(s[0].x, s[0].y, s[0].z);
    if (const auto c = readPts(v->get("centre")); !c.empty()) l.centre = c[0];
    l.lines = readLines(v->get("lines"));
    l.lines2 = readLines(v->get("lines2"));
    l.arcs = readLines(v->get("arcs"));
    if (const auto* a = v->get("line_values"); a && a->isArray())
        for (const auto& x : a->items) l.lineValues.push_back(readNums(&x));
    l.points = readPts(v->get("points"));
    l.hits = readPts(v->get("hits"));
    for (const auto& p : readPts(v->get("vectors"))) l.vectors.push_back(ON_3dVector(p.x, p.y, p.z));
    l.values = readNums(v->get("values"));
    l.ratios = readNums(v->get("ratios"));
    l.thresholds = readNums(v->get("thresholds"));
    for (double x : readNums(v->get("owners"))) l.owners.push_back(std::isfinite(x) ? int(x) : 0);
    for (double x : readNums(v->get("levels"))) l.levels.push_back(std::isfinite(x) ? int(x) : 0);
    l.rose = readNums(v->get("rose"));
    if (const auto* a = v->get("names"); a && a->isArray())
        for (const auto& x : a->items) l.names.push_back(x.isString() ? x.s : std::string());
    if (l.type.empty()) {
        if (why) *why = "the layer has no type";
        return std::nullopt;
    }
    return l;
}

std::vector<GraphAnalysisLayer> analysisLayersFromGraph(const nodes::Graph& graph)
{
    std::vector<GraphAnalysisLayer> out;
    for (const auto& n : graph.nodes()) {
        const nodes::NodeState* s = graph.state(n.id);
        if (!s) continue;
        for (const auto& data : s->outputs)
            for (const auto& v : data)
                if (const std::string* t = v.asText(); t && isAnalysisLayerText(*t))
                    if (auto l = parseAnalysisLayer(*t)) out.push_back({n.id, n.prop("name"), std::move(*l)});
    }
    return out;
}

// ---------------------------------------------------------------- the style

std::optional<AnalysisStyle> parseAnalysisStyle(const std::string& text, const DiagramStyle& st, std::string* why)
{
    std::string err;
    const auto v = json::parse(text, &err);
    if (!v || !v->isObject()) {
        if (why) *why = err.empty() ? "not a JSON object" : err;
        return std::nullopt;
    }
    AnalysisStyle a = defaults(st);
    if (const auto* s = v->get("sheet")) {
        a.width = s->num("width", a.width), a.height = s->num("height", a.height), a.band = s->num("band", a.band);
        a.columns = std::max(1, int(s->num("columns", a.columns)));
        a.marginSide = s->num("margin_side", a.marginSide), a.marginTop = s->num("margin_top", a.marginTop);
        a.marginBottom = s->num("margin_bottom", a.marginBottom);
        a.titleY = s->num("title_y_from_bottom", a.titleY), a.captionY = s->num("caption_y_from_bottom", a.captionY);
        a.ruleY = s->num("rule_y_from_bottom", a.ruleY), a.keyY = s->num("key_y_from_bottom", a.keyY);
        a.rule = lineOf(s->get("rule"), st, a.rule);
        a.keySize = s->num("key_size", a.keySize);
        if (const auto* c = s->get("key_color"); c && c->isString()) a.keyColor = st.color(c->s);
        a.swatch = s->num("swatch", a.swatch), a.swatchHeight = s->num("swatch_height", a.swatchHeight);
    }
    if (const auto* s = v->get("scale_bar")) {
        a.scaleBar = lineOf(s, st, a.scaleBar);
        a.scaleTick = s->num("tick", a.scaleTick), a.scaleTargetPx = s->num("target_px", a.scaleTargetPx), a.scaleSize = s->num("size", a.scaleSize);
    }
    if (const auto* s = v->get("north")) {
        if (const auto* c = s->get("color"); c && c->isString()) a.northColor = st.color(c->s);
        a.northLength = s->num("length", a.northLength), a.northSize = s->num("size", a.northSize);
    }
    if (const auto* s = v->get("shadow")) {
        if (const auto* c = s->get("fill"); c && c->isString()) a.shadowFill = st.color(c->s);
        a.shadowOpacity = s->num("opacity", a.shadowOpacity);
        a.shadowEdge = lineOf(s->get("edge"), st, a.shadowEdge);
        a.shadowLabelZh = s->str("label_zh", a.shadowLabelZh);
    }
    if (const auto* s = v->get("sun")) {
        a.wedgeOpacity = s->num("wedge_opacity", a.wedgeOpacity);
        a.sunPath = lineOf(s->get("path"), st, a.sunPath);
        a.sunPathHidden = lineOf(s->get("path_hidden"), st, a.sunPathHidden);
        a.horizon = lineOf(s->get("horizon"), st, a.horizon);
        a.hourDot = s->num("hour_dot", a.hourDot), a.dome = s->num("dome", a.dome);
        a.sunPathLabelZh = s->str("label_zh", a.sunPathLabelZh);
    }
    if (const auto* r = v->get("ramps")) {
        a.rampSun = colorsOf(r->get("sun"), st, a.rampSun);
        a.rampAir = colorsOf(r->get("air"), st, a.rampAir);
    }
    if (const auto* f = v->get("field")) {
        a.bands = std::clamp(int(f->num("bands", a.bands)), 2, 9);
        if (const auto* c = f->get("contour")) a.contourWidth = c->num("width", a.contourWidth), a.contourOpacity = c->num("opacity", a.contourOpacity);
        a.smooth = std::clamp(int(f->num("smooth", a.smooth)), 0, 5);
        a.blur = std::clamp(int(f->num("blur", a.blur)), 0, 6);
    }
    if (const auto* w = v->get("wind")) {
        if (const auto* l = w->get("line")) {
            if (const auto* c = l->get("color"); c && c->isString()) a.windColor = st.color(c->s);
            a.windMinWidth = l->num("min_width", a.windMinWidth), a.windMaxWidth = l->num("max_width", a.windMaxWidth);
            a.windOpacity = l->num("opacity", a.windOpacity);
        }
        if (const auto d = readNums(w->get("dash_seconds")); d.size() == 2) a.dashOn = d[0], a.dashOff = d[1];
        a.streamSpacingPx = std::max(1.0, w->num("spacing_px", a.streamSpacingPx));
        a.calmShare = std::clamp(w->num("calm_share", a.calmShare), 0.0, 0.9);
        a.minLinePx = std::max(0.0, w->num("min_line_px", a.minLinePx));
        if (const auto* r = w->get("arrow")) {
            a.arrowRatio = r->num("ratio", a.arrowRatio), a.arrowSpacingPx = r->num("spacing_px", a.arrowSpacingPx);
            a.arrowMinPx = r->num("min_px", a.arrowMinPx), a.arrowMaxPx = r->num("max_px", a.arrowMaxPx), a.arrowWidth = r->num("width", a.arrowWidth);
        }
        if (const auto t = readNums(w->get("comfort_thresholds")); t.size() >= 2) a.comfortThresholds = t;
        if (const auto* l = w->get("comfort_labels_zh"); l && l->isArray()) {
            a.comfortLabelsZh.clear();
            for (const auto& x : l->items) a.comfortLabelsZh.push_back(x.s);
        }
        a.windLineLabelZh = w->str("label_line_zh", a.windLineLabelZh);
        a.windArrowLabelZh = w->str("label_arrow_zh", a.windArrowLabelZh);
    }
    if (const auto* s = v->get("sight")) {
        a.seen = lineOf(s->get("seen"), st, a.seen);
        a.blocked = lineOf(s->get("blocked"), st, a.blocked);
        a.eye = s->num("eye", a.eye), a.target = s->num("target", a.target);
        a.seenLabelZh = s->str("label_seen_zh", a.seenLabelZh), a.blockedLabelZh = s->str("label_blocked_zh", a.blockedLabelZh);
    }
    if (const auto* h = v->get("heatmap")) {
        a.heatRamp = colorsOf(h->get("ramp"), st, a.heatRamp);
        a.heatMeshLine = lineOf(h->get("mesh_line"), st, a.heatMeshLine);
    }
    return a;
}

AnalysisStyle analysisStyleFor(const DiagramStyle& st)
{
    const AnalysisStyleText* own = nullptr;
    const AnalysisStyleText* lineage = nullptr;
    for (const auto& t : kAnalysisTexts) {
        if (st.id == t.name) own = &t;
        if (std::string(t.name) == "lineage") lineage = &t;
    }
    if (!own) own = lineage;
    if (own)
        if (auto a = parseAnalysisStyle(own->text, st)) return *a;
    return defaults(st);
}

// ---------------------------------------------------------------- drawing

namespace {

struct Ctx {
    const DiagramStyle& st;
    const AnalysisStyle& as;
    const DiagramSheet& sheet;
    const DiagramTile& tile;
    ON_BoundingBox site;
    double ground = 0;
    std::vector<DiagramItem> under, over;
    struct Key {
        enum Kind { Swatch, Line, Dashed, Arrow, Dot, Ring, Sun, Ramp, Text } kind = Swatch;  // Text: a note (card 42A)
        DiagramColor color;
        double opacity = 1;
        std::string label;
        std::vector<DiagramColor> ramp;       // Ramp: the swatches
        std::vector<std::string> rampLabels;  // Ramp: on the edges between swatches (size - 1), or under each (size)
        std::string unit;
    };
    std::vector<Key> keys;
    std::function<bool(const ON_3dPoint&)> covered;  // under a mass
    double mpu = 1;  // card 41F: metres per model unit (the scale bar is in metres)
    std::vector<DiagramItem> onMasses{};  // card 42A: over the masses' faces, under their outlines
    std::vector<DiagramItem> band{};      // card 42A: drawn in the text band (the wind rose)
    double north = 0;                   // card 42A
    std::function<double(double, double)> groundAt;  // card 46B: on a terrain (empty: flat at `ground`)
    ON_2dPoint P(const ON_3dPoint& p) const { return sheet.project(tile, p); }
    ON_2dPoint G(double x, double y, double dz = 0) const { return P(ON_3dPoint(x, y, (groundAt ? groundAt(x, y) : ground) + dz)); }
};

std::vector<ON_2dPoint> siteRing(const Ctx& c)
{
    const auto& b = c.site;
    return {c.G(b.m_min.x, b.m_min.y), c.G(b.m_max.x, b.m_min.y), c.G(b.m_max.x, b.m_max.y), c.G(b.m_min.x, b.m_max.y)};
}

void drawField(Ctx& c, const std::vector<ON_3dPoint>& pts, const std::vector<double>& vals, std::vector<double> edges,
               const std::vector<DiagramColor>& ramp, bool bandZeroPaper, bool heat, const std::string& unit, const std::string& name,
               const std::vector<std::string>* bandNames = nullptr)
{
    std::vector<double> raw;
    int rnx = 0, rny = 0;
    // Values under the masses (a roof over them) are not the open ground's: left out, filled from around.
    std::vector<ON_3dPoint> P2;
    std::vector<double> V2;
    for (size_t i = 0; i < pts.size() && i < vals.size(); ++i)
        if (!c.covered || !c.covered(pts[i])) P2.push_back(pts[i]), V2.push_back(vals[i]);
    const Grid g = rasterize(P2, V2, c.site, 0, heat ? 0 : c.as.blur, &raw, &rnx, &rny);
    if (g.nx < 3) return;
    const double eps = 1e-6 * std::max(1.0, c.site.Diagonal().Length());
    if (heat) {
        double lo = 1e300, hi = -1e300;
        for (double x : raw)
            if (std::isfinite(x)) lo = std::min(lo, x), hi = std::max(hi, x);
        const double cx = (c.site.m_max.x - c.site.m_min.x) / rnx, cy = (c.site.m_max.y - c.site.m_min.y) / rny;
        for (int j = 0; j < rny; ++j)
            for (int i = 0; i < rnx; ++i) {
                const double v = raw[size_t(j * rnx + i)];
                if (!std::isfinite(v)) continue;
                const double x0 = c.site.m_min.x + i * cx, y0 = c.site.m_min.y + j * cy;
                DiagramItem q = fillItem({{c.G(x0, y0), c.G(x0 + cx, y0), c.G(x0 + cx, y0 + cy), c.G(x0, y0 + cy)}},
                                         rampAt(c.as.heatRamp, hi > lo ? (v - lo) / (hi - lo) : 0.5), 1, "analysis", "heat");
                q.stroke = true, q.strokeColor = c.as.heatMeshLine.color, q.strokeOpacity = c.as.heatMeshLine.opacity, q.width = c.as.heatMeshLine.width;
                c.under.push_back(std::move(q));
            }
        Ctx::Key k;
        k.kind = Ctx::Key::Ramp;
        k.ramp = c.as.heatRamp;
        k.rampLabels = {fmt(lo), fmt(hi)};
        k.label = name;
        k.unit = unit;
        c.keys.push_back(k);
        return;
    }
    if (edges.empty()) edges = analysisBandEdges(V2, c.as.bands);
    const int n = int(edges.size()) + 1;
    // The lowest band under everything, then each higher band over it: what shows is the highest band reached.
    if (!bandZeroPaper) c.under.push_back(fillItem({siteRing(c)}, bandColor(ramp, 0, n), 1, "analysis", "band"));
    std::vector<std::vector<std::vector<ON_2dPoint>>> ringsByLevel;
    for (int k = 1; k < n; ++k) {
        std::vector<std::vector<ON_2dPoint>> rings;
        for (auto& r : superlevel(g, edges[size_t(k - 1)])) {
            // Specks smaller than two cells square are noise of the grid, not a place.
            double ar = 0;
            for (size_t i = 0; i < r.size(); ++i) ar += r[i].x * r[(i + 1) % r.size()].y - r[(i + 1) % r.size()].x * r[i].y;
            if (std::fabs(ar) / 2 < 4 * g.cell * g.cell) continue;
            rings.push_back(soften(r, c.site, eps, c.as.smooth));
        }
        ringsByLevel.push_back(rings);
        if (rings.empty()) continue;
        std::vector<std::vector<ON_2dPoint>> proj;
        for (const auto& r : rings) {
            std::vector<ON_2dPoint> q;
            for (const auto& p : r) q.push_back(c.G(p.x, p.y));
            proj.push_back(std::move(q));
        }
        c.under.push_back(fillItem(std::move(proj), bandColor(ramp, k, n), 1, "analysis", "band"));
    }
    // Contours: hairlines in the deepest colour, along the band edges inside the site.
    DiagramLine cl{ramp.back(), c.as.contourWidth, {}, c.as.contourOpacity, true};
    if (bandZeroPaper) cl.color = mix(ramp.back(), c.st.color("ink"), 0.25);
    for (const auto& rings : ringsByLevel)
        for (const auto& r : rings)
            for (const auto& run : contourRuns(r, c.site, eps)) {
                std::vector<ON_2dPoint> q;
                for (const auto& p : run) q.push_back(c.G(p.x, p.y));
                c.under.push_back(lineItem(q, cl, "analysis", "contour"));
            }
    Ctx::Key k;
    k.kind = Ctx::Key::Ramp;
    for (int i = 0; i < n; ++i) k.ramp.push_back(bandColor(ramp, i, n));
    if (bandNames && int(bandNames->size()) == n) k.rampLabels = *bandNames;
    else
        for (double e : edges) k.rampLabels.push_back(fmt(e));
    k.label = name;
    k.unit = unit;
    c.keys.push_back(k);
}

void drawSun(Ctx& c, const AnalysisLayer& l, bool heat, const ON_3dPoint& domeCentre, double domeR,
             const std::vector<std::array<ON_3dPoint, 3>>* tris = nullptr)
{
    // Shadows: one pale grey (opaque, so overlaps read as one shadow). Card 41F: cut to the analysed ground, so the
    // surroundings' long shadows do not spill over the sheet (the light falls on the site only, too).
    auto clipToSite = [&](std::vector<ON_3dPoint> poly) {
        const double lo[2] = {c.site.m_min.x, c.site.m_min.y}, hi[2] = {c.site.m_max.x, c.site.m_max.y};
        for (int axis = 0; axis < 2; ++axis)
            for (int side = 0; side < 2; ++side) {
                const double edge = side ? hi[axis] : lo[axis];
                auto in = [&](const ON_3dPoint& p) { return side ? p[axis] <= edge : p[axis] >= edge; };
                std::vector<ON_3dPoint> next;
                for (size_t i = 0; i < poly.size(); ++i) {
                    const ON_3dPoint a = poly[i], b = poly[(i + 1) % poly.size()];
                    if (in(a)) next.push_back(a);
                    if (in(a) != in(b)) {
                        const double t = (edge - a[axis]) / (b[axis] - a[axis]);
                        next.push_back(a + t * (b - a));
                    }
                }
                poly.swap(next);
                if (poly.size() < 3) return poly;
            }
        return poly;
    };
    for (const auto& ring0 : l.lines) {
        if (ring0.size() < 3) continue;
        std::vector<ON_3dPoint> ring(ring0.begin(), ring0.end());
        if (ring.size() > 3 && ring.front().DistanceTo(ring.back()) < 1e-9) ring.pop_back();
        if (!heat) ring = clipToSite(ring);
        if (ring.size() < 3) continue;
        std::vector<ON_2dPoint> q;
        for (const auto& p : ring) q.push_back(c.G(p.x, p.y));
        DiagramItem it = fillItem({q}, heat ? DiagramColor{60, 60, 60} : c.as.shadowFill, heat ? 0.55 : c.as.shadowOpacity, "analysis", "shadow");
        c.under.push_back(std::move(it));
    }
    auto onDome = [&](const ON_3dPoint& p, const ON_3dPoint& centre) {
        ON_3dVector d = p - centre;
        if (!d.Unitize()) return ON_3dPoint::UnsetPoint;
        return domeCentre + d * domeR;
    };
    const ON_3dPoint arcCentre = l.centre.IsValid() ? l.centre : ON_3dPoint::Origin;
    // The horizon (dotted) on the ground, and the day's path, thin.
    if (!heat) {
        std::vector<ON_2dPoint> h;
        for (int k = 0; k <= 96; ++k) {
            const double a = 2 * ON_PI * k / 96;
            h.push_back(c.P(domeCentre + ON_3dVector(std::cos(a), std::sin(a), 0) * domeR));
        }
        c.under.insert(c.under.begin(), lineItem(h, c.as.horizon, "analysis", "horizon"));
    }
    // Card 41F: where a mass stands between the eye and the path (a ray from the dome point towards the eye meets one),
    // the path is hidden: drawn dashed and faint, as the grammar's hidden edges, and its hour dots left out.
    const double reach = 4 * domeR + 1;
    auto hidden = [&](const ON_3dPoint& d) {
        return !heat && tris && !tris->empty() && analysisFirstHit(d, d - c.sheet.viewForward * reach, *tris).IsValid();
    };
    for (const auto& arc : l.arcs) {
        if (heat) {
            std::vector<ON_2dPoint> q;
            for (const auto& p : arc) {
                const ON_3dPoint d = onDome(p, arcCentre);
                if (d.IsValid() && d.z >= domeCentre.z - 1e-9) q.push_back(c.P(d));
            }
            if (q.size() >= 2) c.over.push_back(lineItem(q, DiagramLine{c.st.color("ink"), 0.6, {}, 1, false}, "analysis", "sunpath"));
            continue;
        }
        // Runs of seen and hidden points; a run starts on the last point of the one before so they meet.
        std::vector<ON_2dPoint> run;
        int runHidden = -1;
        ON_2dPoint last = ON_2dPoint::UnsetPoint;
        auto flush = [&] {
            if (run.size() >= 2) c.over.push_back(lineItem(run, runHidden == 1 ? c.as.sunPathHidden : c.as.sunPath, "analysis", runHidden == 1 ? "sunpath_hidden" : "sunpath"));
            run.clear();
        };
        for (const auto& p : arc) {
            const ON_3dPoint d = onDome(p, arcCentre);
            if (!d.IsValid() || d.z < domeCentre.z - 1e-9) {
                flush();
                runHidden = -1, last = ON_2dPoint::UnsetPoint;
                continue;
            }
            const int h = hidden(d) ? 1 : 0;
            const ON_2dPoint q = c.P(d);
            if (h != runHidden) {
                flush();
                if (last.IsValid()) run.push_back(last);
                runHidden = h;
            }
            run.push_back(q);
            last = q;
        }
        flush();
    }
    if (!heat) {
        const DiagramColor dot = mix(c.st.color("sun"), c.st.color("ink"), 0.25);
        for (const auto& p : l.points) {
            const ON_3dPoint d = onDome(p, arcCentre);
            if (d.IsValid() && d.z >= domeCentre.z && !hidden(d)) c.over.push_back(circleItem(c.P(d), c.as.hourDot, &dot, nullptr, "analysis", "sun"));
        }
    }
    // The sun and its light: a wedge from the sun to the site's far corners, under the masses (they stand in it).
    if (l.sun.IsValid() && l.sun.z > 0) {
        ON_3dVector s = l.sun;
        s.Unitize();
        const ON_2dPoint S = c.P(domeCentre + s * domeR);
        if (!heat) {
            // The convex hull of the sun and the site's corners: a fan from the sun that covers the ground.
            std::vector<ON_2dPoint> P = siteRing(c);
            P.push_back(S);
            std::sort(P.begin(), P.end(), [](const ON_2dPoint& u, const ON_2dPoint& v) { return u.x < v.x || (u.x == v.x && u.y < v.y); });
            auto turn = [](const ON_2dPoint& o, const ON_2dPoint& u, const ON_2dPoint& v) {
                return (u.x - o.x) * (v.y - o.y) - (u.y - o.y) * (v.x - o.x);
            };
            std::vector<ON_2dPoint> w(2 * P.size());
            size_t k = 0;
            for (size_t i = 0; i < P.size(); ++i) {
                while (k >= 2 && turn(w[k - 2], w[k - 1], P[i]) <= 0) --k;
                w[k++] = P[i];
            }
            for (size_t i = P.size() - 1, t = k + 1; i-- > 0;) {
                while (k >= t && turn(w[k - 2], w[k - 1], P[i]) <= 0) --k;
                w[k++] = P[i];
            }
            w.resize(k > 0 ? k - 1 : 0);
            c.under.insert(c.under.begin(), fillItem({w}, c.st.color("sun"), c.as.wedgeOpacity, "analysis", "sun"));
        }
        const DiagramColor sun = c.st.color("sun");
        if (heat) {
            c.over.push_back(circleItem(S, 5, &sun, nullptr, "analysis", "sun"));
        } else {
            const double k = c.st.drawScale;
            c.over.push_back(circleItem(S, c.st.sunRadius * k, &sun, nullptr, "analysis", "sun"));
            DiagramLine ray{sun, c.st.sunRayWidth * k, {}, 1, true};
            for (int r = 0; r < c.st.sunRays; ++r) {
                const double a = r * 2 * ON_PI / std::max(1, c.st.sunRays);
                const ON_2dVector u(std::cos(a), std::sin(a));
                c.over.push_back(lineItem({S + u * c.st.sunRayInner * k, S + u * c.st.sunRayOuter * k}, ray, "analysis", "sun"));
            }
            if (!l.label.empty()) {
                DiagramItem t = textAt(l.label, 0, S.y - c.st.sunRayOuter * k - 5, 8, 400, c.st.color("ink2"), "analysis");
                t.center.x = S.x - textWidth(t) / 2;
                c.over.push_back(t);
            }
        }
    }
    Ctx::Key k1;
    k1.kind = Ctx::Key::Sun;
    k1.color = c.st.color("sun");
    k1.label = "太阳" + (l.label.empty() ? std::string() : " " + l.label);
    c.keys.push_back(k1);
    Ctx::Key k2;
    k2.kind = Ctx::Key::Swatch;
    k2.color = heat ? DiagramColor{60, 60, 60} : c.as.shadowFill;
    k2.opacity = heat ? 0.55 : 1;
    k2.label = c.as.shadowLabelZh;
    c.keys.push_back(k2);
    if (!l.arcs.empty()) {
        Ctx::Key k3;
        k3.kind = Ctx::Key::Line;
        k3.color = heat ? c.st.color("ink") : c.as.sunPath.color;
        k3.label = c.as.sunPathLabelZh;
        c.keys.push_back(k3);
    }
}

void drawWind(Ctx& c, const AnalysisLayer& l, bool heat)
{
    const auto& th = l.thresholds.size() >= 2 ? l.thresholds : c.as.comfortThresholds;
    if (!l.points.empty() && l.values.size() == l.points.size()) {
        std::vector<std::string> names;
        if (c.as.comfortLabelsZh.size() == th.size() + 1) names = c.as.comfortLabelsZh;
        if (heat) drawField(c, l.points, l.values, {}, c.as.heatRamp, false, true, "m/s", "风速");
        else drawField(c, l.points, l.values, th, c.as.rampAir, true, false, "", "舒适度", names.empty() ? nullptr : &names);
    }
    // Streamlines: dashes of equal time, so their length follows the speed; weight follows it too.
    double vmin = 1e300, vmax = -1e300;
    for (const auto& vs : l.lineValues)
        for (double v : vs)
            if (std::isfinite(v)) vmin = std::min(vmin, v), vmax = std::max(vmax, v);
    if (!(vmax > vmin)) vmin = 0, vmax = std::max(1.0, vmax);
    const DiagramColor col = heat ? c.st.color("ink") : c.as.windColor;
    auto inside = [&](const ON_3dPoint& p) {
        return p.x >= c.site.m_min.x && p.x <= c.site.m_max.x && p.y >= c.site.m_min.y && p.y <= c.site.m_max.y;
    };
    // Evenly spaced lines (non heat map): longest first, a line stops where it comes nearer than the style's spacing to a
    // line already drawn, or to itself a lap earlier; loops in the lee and lines crowding into a jet are cut.
    std::vector<std::vector<ON_3dPoint>> lines;
    std::vector<std::vector<double>> speeds;
    if (heat) {
        lines = l.lines, speeds = l.lineValues;
    } else {
        const double sep = c.as.streamSpacingPx / std::max(1e-12, c.sheet.scale), test = 0.6 * sep;
        // The site's brisk speed: the 90th percentile of the field (else of the lines); calm is a share of it.
        double calm = -1;
        {
            std::vector<double> all;
            for (size_t i = 0; i < l.values.size() && i < l.points.size(); ++i)
                if (std::isfinite(l.values[i]) && inside(ON_3dPoint(l.points[i].x, l.points[i].y, c.ground))) all.push_back(l.values[i]);
            if (all.empty())
                for (const auto& vs : l.lineValues)
                    for (double v : vs)
                        if (std::isfinite(v)) all.push_back(v);
            if (!all.empty()) {
                const size_t at = std::min(all.size() - 1, size_t(0.9 * double(all.size())));
                std::nth_element(all.begin(), all.begin() + std::ptrdiff_t(at), all.end());
                calm = c.as.calmShare * all[at];
            }
        }
        struct Mark {
            ON_3dPoint p;
            size_t line;
            double along;
        };
        std::unordered_map<long long, std::vector<Mark>> grid;
        auto key = [&](double x, double y) { return (long long)std::floor(x / sep) * 1000003LL + (long long)std::floor(y / sep); };
        std::vector<size_t> order(l.lines.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        auto lengthOf = [&](size_t i) {
            double L = 0;
            for (size_t k = 1; k < l.lines[i].size(); ++k) L += l.lines[i][k].DistanceTo(l.lines[i][k - 1]);
            return L;
        };
        std::vector<double> lens(order.size());
        for (size_t i = 0; i < order.size(); ++i) lens[i] = lengthOf(i);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return lens[a] > lens[b]; });
        for (size_t li : order) {
            const auto& src = l.lines[li];
            const std::vector<double>* sp = li < l.lineValues.size() ? &l.lineValues[li] : nullptr;
            std::vector<ON_3dPoint> kept;
            std::vector<double> keptV;
            std::vector<long long> keys;
            double along = 0;
            for (size_t k = 0; k < src.size(); ++k) {
                const ON_3dPoint p(src[k].x, src[k].y, c.ground);
                if (k) along += p.DistanceTo(ON_3dPoint(src[k - 1].x, src[k - 1].y, c.ground));
                if (!inside(p)) {
                    if (kept.empty()) continue;
                    break;
                }
                // Card 41F: the calm lee is the comfort tint's; a line starts once the wind picks up and ends where it drops.
                if (sp && k < sp->size() && std::isfinite((*sp)[k]) && (*sp)[k] < calm) {
                    if (kept.empty()) continue;
                    break;
                }
                bool near = false;
                for (int dx = -1; dx <= 1 && !near; ++dx)
                    for (int dy = -1; dy <= 1 && !near; ++dy) {
                        auto it = grid.find(key(p.x + dx * sep, p.y + dy * sep));
                        if (it == grid.end()) continue;
                        for (const Mark& m : it->second)
                            if ((m.line != li || along - m.along > 3 * sep) && m.p.DistanceTo(p) < test) {
                                near = true;
                                break;
                            }
                    }
                if (near) break;
                kept.push_back(p);
                keptV.push_back(sp && k < sp->size() ? (*sp)[k] : 1);
                const long long kk = key(p.x, p.y);
                grid[kk].push_back({p, li, along});
                keys.push_back(kk);
            }
            double L = 0;
            for (size_t k = 1; k < kept.size(); ++k) L += kept[k].DistanceTo(kept[k - 1]);
            if (L < std::max(2.5 * sep, c.as.minLinePx / std::max(1e-12, c.sheet.scale))) {  // too short to read: not drawn, and not in the way of others
                for (long long kk : keys) {
                    auto& v = grid[kk];
                    v.erase(std::remove_if(v.begin(), v.end(), [&](const Mark& m) { return m.line == li; }), v.end());
                }
                continue;
            }
            lines.push_back(std::move(kept));
            speeds.push_back(std::move(keptV));
        }
    }
    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        const std::vector<double>* sp = li < speeds.size() ? &speeds[li] : nullptr;
        if (line.size() < 2) continue;
        if (heat) {
            std::vector<ON_2dPoint> q;
            for (const auto& p : line) {
                if (!inside(p)) {
                    if (q.size() >= 2) c.over.push_back(lineItem(q, DiagramLine{col, 0.5, {}, 0.8, false}, "analysis", "stream"));
                    q.clear();
                    continue;
                }
                q.push_back(c.G(p.x, p.y));
            }
            if (q.size() >= 2) c.over.push_back(lineItem(q, DiagramLine{col, 0.5, {}, 0.8, false}, "analysis", "stream"));
            continue;
        }
        // Time along the line; a phase per line so dashes do not line up across lines.
        const double period = c.as.dashOn + c.as.dashOff;
        double t = std::fmod(double((li * 7919) % 97) / 97.0 * period, period);
        std::vector<ON_2dPoint> dash;
        std::vector<double> dashV;
        auto flush = [&] {
            if (dash.size() >= 2) {
                double m = 0;
                for (double v : dashV) m += v;
                m /= std::max<size_t>(1, dashV.size());
                const double f = std::clamp((m - vmin) / (vmax - vmin), 0.0, 1.0);
                DiagramLine dl{col, c.as.windMinWidth + (c.as.windMaxWidth - c.as.windMinWidth) * std::sqrt(f), {}, c.as.windOpacity, true};
                c.under.push_back(lineItem(dash, dl, "analysis", "stream"));
            }
            dash.clear(), dashV.clear();
        };
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            const ON_3dPoint a = line[i], b = line[i + 1];
            const double va = sp && i < sp->size() ? (*sp)[i] : 1, vb = sp && i + 1 < sp->size() ? (*sp)[i + 1] : va;
            const double v = std::max(0.05, 0.5 * (va + vb));
            const double dt = a.DistanceTo(b) / v;
            const bool on = std::fmod(t, period) < c.as.dashOn;
            if (on && inside(a) && inside(b)) {
                if (dash.empty()) dash.push_back(c.G(a.x, a.y));
                dash.push_back(c.G(b.x, b.y));
                dashV.push_back(v);
            } else {
                flush();
            }
            t += dt;
        }
        flush();
    }
    // Windy places: small red see-through arrows along the flow, on a lattice, where the speed-up passes the style's.
    if (!heat && !l.ratios.empty() && l.ratios.size() == l.points.size() && l.vectors.size() == l.points.size()) {
        const double step = c.as.arrowSpacingPx / std::max(1e-9, c.sheet.scale);
        double rmax = c.as.arrowRatio;
        for (double r : l.ratios)
            if (std::isfinite(r)) rmax = std::max(rmax, r);
        // Nearest field point to each lattice node (a coarse bucket grid).
        const double cell = std::max(step / 2, 1e-9);
        std::unordered_map<long long, std::vector<size_t>> buckets;
        auto key = [&](double x, double y) {
            return (long long)std::floor((x - c.site.m_min.x) / cell) * 1000003LL + (long long)std::floor((y - c.site.m_min.y) / cell);
        };
        for (size_t i = 0; i < l.points.size(); ++i) buckets[key(l.points[i].x, l.points[i].y)].push_back(i);
        const DiagramColor red = c.st.color("op");
        bool any = false;
        for (double y = c.site.m_min.y + step / 2; y < c.site.m_max.y; y += step)
            for (double x = c.site.m_min.x + step / 2; x < c.site.m_max.x; x += step) {
                size_t best = l.points.size();
                double bd = cell * cell;
                for (const long long kk : {key(x, y), key(x - cell, y), key(x + cell, y), key(x, y - cell), key(x, y + cell)}) {
                    auto it = buckets.find(kk);
                    if (it == buckets.end()) continue;
                    for (size_t i : it->second) {
                        const double d = (l.points[i].x - x) * (l.points[i].x - x) + (l.points[i].y - y) * (l.points[i].y - y);
                        if (d < bd) bd = d, best = i;
                    }
                }
                if (best >= l.points.size() || !(l.ratios[best] >= c.as.arrowRatio)) continue;
                ON_3dVector d = l.vectors[best];
                d.z = 0;
                if (!d.Unitize()) continue;
                const double f = rmax > c.as.arrowRatio ? (l.ratios[best] - c.as.arrowRatio) / (rmax - c.as.arrowRatio) : 0.5;
                const double len = (c.as.arrowMinPx + (c.as.arrowMaxPx - c.as.arrowMinPx) * f) / c.sheet.scale;
                const ON_3dPoint m(x, y, c.groundAt ? c.groundAt(x, y) : c.ground);  // card 46B: on the terrain
                const ON_2dPoint A = c.P(m - d * (len / 2)), B = c.P(m + d * (len / 2));
                const double w = c.as.arrowWidth * 0.5 * (0.8 + 0.4 * f);
                auto shape = arrowShape(A, B, w, std::max(3.5, 0.45 * A.DistanceTo(B)), w * 2.4);
                if (shape.empty()) continue;
                c.over.push_back(fillItem({shape}, red, c.st.arrowRedOpacity, "analysis", "arrow_red"));
                any = true;
            }
        if (any) {
            Ctx::Key k;
            k.kind = Ctx::Key::Arrow;
            k.color = red;
            k.opacity = c.st.arrowRedOpacity;
            k.label = c.as.windArrowLabelZh + " >" + fmt(c.as.arrowRatio) + "×";
            c.keys.push_back(k);
        }
    }
    if (!l.lines.empty()) {
        Ctx::Key k;
        k.kind = Ctx::Key::Line;
        k.color = col;
        k.label = c.as.windLineLabelZh;
        c.keys.insert(c.keys.begin(), k);
    }
    // Where the wind comes from: the grammar's black fat arrow (the main force). Card 46B: inside the site from its upwind
    // corner (or edge middle), so it stays in its tile (outside, it ran into the text band or off the tile).
    if (!heat && !l.vectors.empty()) {
        ON_3dVector m = ON_3dVector::ZeroVector;
        for (const auto& v : l.vectors) m += ON_3dVector(v.x, v.y, 0);
        if (m.Unitize()) {
            const ON_3dPoint ctr = c.site.Center();
            // The site's corner (or edge middle) furthest upwind.
            ON_3dPoint best = ctr;
            double far = 1e300;
            for (double fx : {0.0, 0.5, 1.0})
                for (double fy : {0.0, 0.5, 1.0}) {
                    if (fx == 0.5 && fy == 0.5) continue;
                    const ON_3dPoint q(c.site.m_min.x + fx * (c.site.m_max.x - c.site.m_min.x), c.site.m_min.y + fy * (c.site.m_max.y - c.site.m_min.y), c.ground);
                    const double d = (q - ctr) * m;
                    if (d < far) far = d, best = q;
                }
            const double k = c.st.drawScale;
            if (c.groundAt) best.z = c.groundAt(best.x, best.y);
            const ON_2dPoint B0 = c.P(best);
            ON_2dVector dir = c.P(best + m) - B0;
            if (dir.Unitize()) {
                ON_2dPoint A = B0 + dir * 8, B = A + dir * 34;
                // Kept in the tile's drawing area (above its text band).
                const double x0 = c.tile.x + 4, x1 = c.tile.x + c.tile.w - 4, y0 = c.tile.y + 4, y1 = c.tile.drawingBottom - 4;
                if (c.tile.w > 0 && c.tile.drawingBottom > c.tile.y) {
                    double sx = 0, sy = 0;
                    for (const ON_2dPoint& p : {A, B}) {
                        sx = std::max(sx, x0 - p.x), sx = std::min(sx, x1 - p.x);
                        sy = std::max(sy, y0 - p.y), sy = std::min(sy, y1 - p.y);
                    }
                    A.x += sx, B.x += sx, A.y += sy, B.y += sy;
                }
                auto shape = arrowShape(A, B, c.st.arrowWidth * k * 0.5, c.st.arrowHeadLength * k, c.st.arrowWidth * k * 0.5 * c.st.arrowHeadWidth);
                if (!shape.empty()) c.over.push_back(fillItem({shape}, c.st.arrowColor, c.st.arrowOpacity, "analysis", "arrow"));
            }
        }
    }
}

void drawSight(Ctx& c, const AnalysisLayer& l, bool heat, const std::vector<std::array<ON_3dPoint, 3>>& tris)
{
    DiagramLine seen = c.as.seen, blocked = c.as.blocked;
    if (heat) seen = DiagramLine{DiagramColor{40, 170, 60}, 0.6, {}, 1, false}, blocked = DiagramLine{DiagramColor{220, 30, 30}, 0.6, {}, 1, false};
    std::vector<ON_3dPoint> eyes, targets;
    auto addUnique = [](std::vector<ON_3dPoint>& v, const ON_3dPoint& p) {
        for (const auto& q : v)
            if (q.DistanceTo(p) < 1e-6) return;
        v.push_back(p);
    };
    auto at = [&](const ON_3dPoint& p) { return c.P(p); };
    for (const auto& line : l.lines) {
        if (line.size() < 2) continue;
        c.over.push_back(lineItem({at(line.front()), at(line.back())}, seen, "analysis", "seen"));
        addUnique(eyes, line.front()), addUnique(targets, line.back());
    }
    for (size_t i = 0; i < l.lines2.size(); ++i) {
        const auto& line = l.lines2[i];
        if (line.size() < 2) continue;
        const ON_3dPoint a = line.front(), b = line.back();
        ON_3dPoint h = i < l.hits.size() ? l.hits[i] : ON_3dPoint::UnsetPoint;
        if (!h.IsValid() && !heat) h = analysisFirstHit(a, b, tris);
        if (h.IsValid() && !heat) {
            c.over.push_back(lineItem({at(a), at(h)}, seen, "analysis", "seen"));
            c.over.push_back(lineItem({at(h), at(b)}, blocked, "analysis", "blocked"));
        } else {
            c.over.push_back(lineItem({at(a), at(b)}, blocked, "analysis", "blocked"));
        }
        addUnique(eyes, a), addUnique(targets, b);
    }
    const DiagramColor ink = c.st.color("ink"), paper = c.st.color("paper");
    DiagramLine ring{ink, 0.8, {}, 1, false};
    for (const auto& t : targets) c.over.push_back(circleItem(at(t), c.as.target, &paper, &ring, "analysis", "target"));
    for (const auto& e : eyes) c.over.push_back(circleItem(at(e), c.as.eye, &ink, nullptr, "analysis", "eye"));
    Ctx::Key k1;
    k1.kind = Ctx::Key::Line;
    k1.color = seen.color;
    k1.label = c.as.seenLabelZh;
    Ctx::Key k2;
    k2.kind = heat ? Ctx::Key::Line : Ctx::Key::Dashed;
    k2.color = blocked.color;
    k2.label = c.as.blockedLabelZh;
    Ctx::Key k3;
    k3.kind = Ctx::Key::Dot;
    k3.color = ink;
    k3.label = "视点";
    Ctx::Key k4;
    k4.kind = Ctx::Key::Ring;
    k4.color = ink;
    k4.label = "目标";
    c.keys.insert(c.keys.end(), {k3, k4, k1, k2});
}

// The text band: number, title, caption; a hairline; the key row (legend left, scale bar and north arrow right).
// ---------------------------------------------------------------- card 42A: on the buildings

// Seen from the eye: nothing of the masses between the point and the eye (the point nudged off its face first).
bool seenFromEye(const Ctx& c, const ON_3dPoint& p, const ON_3dVector& n, const std::vector<std::array<ON_3dPoint, 3>>& tris)
{
    ON_3dVector eye = -c.sheet.viewForward;
    if (!eye.Unitize()) return true;
    const double size = std::max(1e-9, c.site.Diagonal().Length());
    const ON_3dPoint a = p + n * (1e-4 * size) + eye * (1e-4 * size);
    return !analysisFirstHit(a, a + eye * (4 * size), tris).IsValid();
}

// Residential sunlight to the code. Axonometric: a dot at every window-sill point of the facades seen from the eye,
// white where the floor gets the hours, red where it does not (red only for what fails). Plan: the facades' points
// seen from above (a column red when any floor in it fails), each building's name and its worst floor.
void drawSunlight(Ctx& c, const AnalysisLayer& l, bool plan, const std::vector<std::array<ON_3dPoint, 3>>& tris)
{
    const double need = l.thresholds.empty() ? 2 : l.thresholds.front();
    const DiagramColor ink = c.st.color("ink"), paper = c.st.color("paper"), red = c.st.color("op");
    // Passing points are a light texture (a fine grey ring); failing ones solid red and a little larger, so the red reads
    // first.
    DiagramLine ring{mix(c.st.color("line"), ink, plan ? 0.55 : 0.35), plan ? 0.5 : 0.4, {}, 1, false};
    const double r = plan ? 1.25 : 0.8, rf = plan ? 1.35 : 1.15;
    size_t fails = 0;
    for (double h : l.values) fails += h < need - 1e-9;
    if (!plan) {
        ON_3dVector eye = -c.sheet.viewForward;
        eye.Unitize();
        // Back to front, so nearer dots lie over farther ones.
        std::vector<size_t> order;
        for (size_t i = 0; i < l.points.size() && i < l.values.size() && i < l.vectors.size(); ++i)
            if (l.vectors[i] * eye > 0.05 && seenFromEye(c, l.points[i], l.vectors[i], tris)) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return c.sheet.depth(l.points[a]) > c.sheet.depth(l.points[b]); });
        for (size_t i : order) {
            const bool ok = l.values[i] >= need - 1e-9;
            c.over.push_back(ok ? circleItem(c.P(l.points[i]), r, &paper, &ring, "analysis", "pass") : circleItem(c.P(l.points[i]), rf, &red, nullptr, "analysis", "fails"));
        }
    } else {
        // A column of a facade (the same place in plan, every floor): red when any of its floors fails.
        std::map<std::pair<long long, long long>, std::pair<ON_3dPoint, bool>> cols;
        const double q = std::max(1e-9, 0.05 * c.site.Diagonal().Length() / 100);
        for (size_t i = 0; i < l.points.size() && i < l.values.size(); ++i) {
            const auto key = std::make_pair(std::llround(l.points[i].x / q), std::llround(l.points[i].y / q));
            auto [it, fresh] = cols.try_emplace(key, l.points[i], true);
            it->second.second = it->second.second && l.values[i] >= need - 1e-9;
            if (l.points[i].z > it->second.first.z) it->second.first.z = l.points[i].z;
        }
        for (const auto& [k, v] : cols)
            if (v.second) c.over.push_back(circleItem(c.P(v.first), r, &paper, &ring, "analysis", "pass"));
        for (const auto& [k, v] : cols)
            if (!v.second) c.over.push_back(circleItem(c.P(v.first), rf, &red, nullptr, "analysis", "fails"));
        // Each building: its name and its worst floor in the middle of its roof.
        std::map<int, std::pair<int, double>> worst;  // building -> (floor, hours)
        for (size_t i = 0; i < l.values.size() && i < l.owners.size() && i < l.levels.size(); ++i) {
            auto [it, fresh] = worst.try_emplace(l.owners[i], l.levels[i], l.values[i]);
            if (!fresh && (l.values[i] < it->second.second - 1e-9 || (std::fabs(l.values[i] - it->second.second) < 1e-9 && l.levels[i] < it->second.first)))
                it->second = {l.levels[i], l.values[i]};
        }
        for (const auto& [b, w] : worst) {
            if (b < 0 || size_t(b) >= l.lines.size() || l.lines[size_t(b)].size() < 4) continue;
            const auto& box = l.lines[size_t(b)];
            const ON_3dPoint mid((box[0].x + box[2].x) / 2, (box[0].y + box[2].y) / 2, box[0].z);
            const ON_2dPoint at = c.P(mid);
            const std::string name = size_t(b) < l.names.size() ? l.names[size_t(b)] : std::to_string(b + 1) + "#";
            char line2[64];
            std::snprintf(line2, sizeof line2, "%dF %.1f h", w.first, w.second);
            const bool ok = w.second >= need - 1e-9;
            DiagramItem t1 = textAt(name, 0, at.y - 1.5, 8.5, 600, ink, "analysis");
            t1.center.x = at.x - textWidth(t1) / 2;
            DiagramItem t2 = textAt(line2, 0, at.y + 8, 7, 400, ok ? c.st.color("ink2") : red, "analysis");
            t2.center.x = at.x - textWidth(t2) / 2;
            t2.role = ok ? "pass" : "fails";
            c.over.push_back(t1), c.over.push_back(t2);
        }
    }
    Ctx::Key k1;
    k1.kind = Ctx::Key::Ring;
    k1.color = ink;
    char b[64];
    std::snprintf(b, sizeof b, "≥ %g h 达标", need);
    k1.label = b;
    c.keys.push_back(k1);
    Ctx::Key k2;
    k2.kind = Ctx::Key::Dot;
    k2.color = red;
    std::snprintf(b, sizeof b, "不足 %g h", need);
    k2.label = b;
    c.keys.push_back(k2);
    Ctx::Key k3;
    k3.kind = Ctx::Key::Text;
    k3.label = l.label;
    c.keys.push_back(k3);
    (void)fails;
}

// A year's radiation on the roofs and facades seen from the eye: each patch in the ground's single-hue bands (a step
// darker on the side faces, so the masses keep their light), laid over the masses' faces under their outlines.
void drawFacade(Ctx& c, const AnalysisLayer& l, bool heat, const std::vector<std::array<ON_3dPoint, 3>>& tris)
{
    if (l.values.empty()) return;
    ON_3dVector eye = -c.sheet.viewForward;
    if (!eye.Unitize()) return;
    const std::vector<double> edges = l.thresholds.size() >= 1 ? l.thresholds : analysisBandEdges(l.values, c.as.bands);
    const int n = int(edges.size()) + 1;
    double lo = 1e300, hi = -1e300;
    for (double v : l.values)
        if (std::isfinite(v)) lo = std::min(lo, v), hi = std::max(hi, v);
    auto colourOf = [&](double v, const ON_3dVector& nrm) {
        DiagramColor col;
        if (heat) col = rampAt(c.as.heatRamp, hi > lo ? (v - lo) / (hi - lo) : 0.5);
        else {
            int k = 0;
            while (k < n - 1 && v >= edges[size_t(k)]) ++k;
            col = bandColor(c.as.rampSun, k, n);
        }
        if (nrm.z < c.st.topMinZ) {  // a side: a step darker, the right-facing one more (as the masses' two greys)
            const double f = nrm * c.sheet.viewRight > 0 ? 0.86 : 0.94;
            col = mix(DiagramColor{0, 0, 0}, col, f);
        }
        return col;
    };
    // A patch is drawn when its corners and centre are all seen; partly seen ones are cut in four (twice) at the edges of
    // what hides them.
    std::function<void(const std::vector<ON_3dPoint>&, const ON_3dVector&, const DiagramColor&, int)> put =
        [&](const std::vector<ON_3dPoint>& ring, const ON_3dVector& nrm, const DiagramColor& col, int depth) {
            ON_3dPoint ctr(0, 0, 0);
            for (const auto& p : ring) ctr = ctr + p;
            ctr = ctr * (1.0 / double(ring.size()));
            int seen = seenFromEye(c, ctr, nrm, tris) ? 1 : 0, total = 1;
            for (const auto& p : ring) seen += seenFromEye(c, p + (ctr - p) * 0.04, nrm, tris), ++total;
            if (seen == 0) return;
            if (seen < total && depth < 2 && ring.size() == 4) {
                const ON_3dPoint m01 = (ring[0] + ring[1]) * 0.5, m12 = (ring[1] + ring[2]) * 0.5, m23 = (ring[2] + ring[3]) * 0.5, m30 = (ring[3] + ring[0]) * 0.5;
                put({ring[0], m01, ctr, m30}, nrm, col, depth + 1);
                put({m01, ring[1], m12, ctr}, nrm, col, depth + 1);
                put({ctr, m12, ring[2], m23}, nrm, col, depth + 1);
                put({m30, ctr, m23, ring[3]}, nrm, col, depth + 1);
                return;
            }
            if (seen * 2 < total) return;
            std::vector<ON_2dPoint> q;
            for (const auto& p : ring) q.push_back(c.P(p));
            DiagramItem it = fillItem({q}, col, 1, "analysis", "facade");
            it.stroke = true, it.strokeColor = col, it.width = 0.35;
            if (heat) it.strokeColor = c.as.heatMeshLine.color, it.strokeOpacity = c.as.heatMeshLine.opacity, it.width = c.as.heatMeshLine.width;
            c.onMasses.push_back(std::move(it));
        };
    std::vector<size_t> order;
    for (size_t i = 0; i < l.lines.size() && i < l.values.size() && i < l.vectors.size(); ++i)
        if (l.lines[i].size() >= 3 && l.vectors[i] * eye > 0.02) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return c.sheet.depth(l.points.size() > a ? l.points[a] : l.lines[a][0]) > c.sheet.depth(l.points.size() > b ? l.points[b] : l.lines[b][0]);
    });
    for (size_t i : order) put(l.lines[i], l.vectors[i], colourOf(l.values[i], l.vectors[i]), 0);
    Ctx::Key k;
    k.kind = Ctx::Key::Ramp;
    if (heat) {
        k.ramp = c.as.heatRamp;
        k.rampLabels = {fmt(lo), fmt(hi)};
    } else {
        for (int i = 0; i < n; ++i) k.ramp.push_back(bandColor(c.as.rampSun, i, n));
        for (double e : edges) k.rampLabels.push_back(fmt(e));
    }
    k.label = "辐射";
    k.unit = l.unit.empty() ? "kWh/m²" : l.unit;
    c.keys.push_back(k);
}

// The year's wind rose in the drawing's top right corner: a thin petal a direction, its length how often the wind blows
// from there (north up as the plan's north).
void drawRose(Ctx& c, const AnalysisLayer& l, const DiagramTile& tile)
{
    if (l.rose.size() < 4) return;
    double fmax = 0;
    for (double f : l.rose) fmax = std::max(fmax, std::isfinite(f) ? f : 0);
    if (!(fmax > 0)) return;
    // In the text band, at the right end of the title's line (titles are short), above the scale bar and the north
    // arrow: the drawing keeps the whole tile.
    const double R = 15;
    const ON_2dPoint o(tile.x + tile.w - c.st.caption.x - R - 2, tile.y + tile.h - c.as.titleY - 3);
    const ON_3dPoint w0 = c.site.Center();
    const double north = c.north * ON_PI / 180;
    auto dirOf = [&](double from) {  // drawing direction towards where the wind comes from
        const double a = from * ON_PI / 180;
        const ON_3dVector v(std::sin(a), std::cos(a), 0);
        const ON_3dVector t(v.x * std::cos(north) - v.y * std::sin(north), v.x * std::sin(north) + v.y * std::cos(north), 0);
        ON_2dVector d = c.P(w0 + t) - c.P(w0);
        if (!d.Unitize()) d = ON_2dVector(0, -1);
        return d;
    };
    const DiagramColor ink = c.st.color("ink"), line = c.st.color("line");
    DiagramLine circle{line, 0.5, {}, 1, false};
    c.band.push_back(circleItem(o, R, nullptr, &circle, "legend", "rose"));
    c.band.push_back(circleItem(o, R / 2, nullptr, &circle, "legend", "rose"));
    const int n = int(l.rose.size());
    const double half = ON_PI / n * 0.62;
    for (int s = 0; s < n; ++s) {
        const double f = std::isfinite(l.rose[size_t(s)]) ? l.rose[size_t(s)] / fmax : 0;
        if (f <= 0) continue;
        const double from = s * 360.0 / n;
        const ON_2dVector a = dirOf(from - half * 180 / ON_PI), b = dirOf(from + half * 180 / ON_PI);
        DiagramItem it = fillItem({{o, o + a * (R * f), o + b * (R * f)}}, c.as.windColor, 0.55, "legend", "rose");
        it.stroke = true, it.strokeColor = c.as.windColor, it.width = 0.5;
        c.band.push_back(std::move(it));
    }
    const ON_2dVector nd = dirOf(0);
    DiagramItem t = textAt("N", 0, 0, 6.5, 500, ink, "legend");
    const ON_2dPoint at = o + nd * (R + 5);
    t.center = ON_2dPoint(at.x - textWidth(t) / 2, at.y + 2.3);
    c.band.push_back(t);
    // What the rose is, under the north arrow's letter, left of the rose.
    DiagramItem k = textAt(l.label.empty() ? std::string("风玫瑰") : "风玫瑰 " + l.label, 0, 0, 7, 400, c.as.keyColor, "legend", 0, true);
    k.center = ON_2dPoint(o.x - R - 4, o.y + 2.5);
    c.band.push_back(k);
}

void drawBand(Ctx& c, DiagramTile& tile, int index, const std::string& title, const std::string& caption, double north)
{
    const DiagramStyle& st = c.st;
    const AnalysisStyle& as = c.as;
    const double x0 = tile.x, bottom = tile.y + tile.h;
    char num[8];
    std::snprintf(num, sizeof num, "%02d", index + 1);
    tile.number = num, tile.title = title, tile.caption = caption;
    auto& items = tile.items;
    items.push_back(textAt(num, x0 + st.number.x, bottom - as.titleY, st.number.size, st.number.weight, st.number.color, "text"));
    items.push_back(textAt(title, x0 + st.title.x, bottom - as.titleY, st.title.size, st.title.weight, st.title.color, "text", st.title.letterSpacing));
    items.push_back(textAt(caption, x0 + st.caption.x, bottom - as.captionY, st.caption.size, st.caption.weight, st.caption.color, "text"));
    items.push_back(lineItem({ON_2dPoint(x0 + st.caption.x, bottom - as.ruleY), ON_2dPoint(x0 + tile.w - st.caption.x, bottom - as.ruleY)}, as.rule,
                             "legend", "rule"));
    // Key row.
    const double y = bottom - as.keyY;       // text baseline
    const double sy = y - as.swatchHeight + 1;  // swatch top
    double x = x0 + st.caption.x;
    const DiagramColor kc = as.keyColor;
    for (const auto& k : c.keys) {
        switch (k.kind) {
        case Ctx::Key::Swatch:
            items.push_back(fillItem({{ON_2dPoint(x, sy), ON_2dPoint(x + as.swatch, sy), ON_2dPoint(x + as.swatch, sy + as.swatchHeight),
                                       ON_2dPoint(x, sy + as.swatchHeight)}},
                                     k.color, k.opacity, "legend", "key"));
            x += as.swatch + 4;
            break;
        case Ctx::Key::Line:
        case Ctx::Key::Dashed: {
            DiagramLine l{k.color, k.kind == Ctx::Key::Dashed ? 0.9 : 1.0, {}, 1, true};
            if (k.kind == Ctx::Key::Dashed) l.dash = {2.4, 2.2};
            items.push_back(lineItem({ON_2dPoint(x, sy + as.swatchHeight / 2), ON_2dPoint(x + as.swatch, sy + as.swatchHeight / 2)}, l, "legend", "key"));
            x += as.swatch + 4;
            break;
        }
        case Ctx::Key::Arrow: {
            auto s = arrowShape(ON_2dPoint(x, sy + as.swatchHeight / 2), ON_2dPoint(x + as.swatch, sy + as.swatchHeight / 2), 0.9, 5, 2.6);
            items.push_back(fillItem({s}, k.color, k.opacity, "legend", "arrow_red"));
            x += as.swatch + 4;
            break;
        }
        case Ctx::Key::Dot:
        case Ctx::Key::Ring: {
            const DiagramColor paper = st.color("paper");
            DiagramLine r{k.color, 0.8, {}, 1, false};
            items.push_back(circleItem(ON_2dPoint(x + 3, sy + as.swatchHeight / 2), k.kind == Ctx::Key::Dot ? as.eye : as.target,
                                       k.kind == Ctx::Key::Dot ? &k.color : &paper, k.kind == Ctx::Key::Ring ? &r : nullptr, "legend", "key"));
            x += 10;
            break;
        }
        case Ctx::Key::Text:
            break;
        case Ctx::Key::Sun: {
            items.push_back(circleItem(ON_2dPoint(x + 4, sy + as.swatchHeight / 2), 3.6, &k.color, nullptr, "legend", "sun"));
            x += 12;
            break;
        }
        case Ctx::Key::Ramp: {
            if (!k.label.empty()) {
                DiagramItem t = textAt(k.label, x, y, as.keySize, 400, kc, "legend");
                x += textWidth(t) + 6;
                items.push_back(t);
            }
            double w = as.swatch * 1.5;  // wide enough for the labels over it
            for (const auto& s : k.rampLabels) w = std::max(w, textWidth(textAt(s, 0, 0, as.keySize - 1.5, 400, kc, "legend")) + 6);
            const bool under = k.rampLabels.size() == k.ramp.size();  // a name per band (comfort)
            for (size_t i = 0; i < k.ramp.size(); ++i) {
                DiagramItem s = fillItem({{ON_2dPoint(x + i * w, sy), ON_2dPoint(x + (i + 1) * w, sy), ON_2dPoint(x + (i + 1) * w, sy + as.swatchHeight),
                                           ON_2dPoint(x + i * w, sy + as.swatchHeight)}},
                                         k.ramp[i], 1, "legend", "key");
                s.stroke = true, s.strokeColor = st.color("line"), s.width = 0.4;
                items.push_back(s);
            }
            // Edge values above the bar (between swatches), or each band's name above its swatch.
            const double ty = sy - 3;
            if (under) {
                for (size_t i = 0; i < k.rampLabels.size(); ++i) {
                    DiagramItem t = textAt(k.rampLabels[i], 0, ty, as.keySize - 1.5, 400, kc, "legend");
                    t.center.x = x + (i + 0.5) * w - textWidth(t) / 2;
                    items.push_back(t);
                }
            } else if (k.rampLabels.size() == 2 && k.ramp.size() > 3) {  // a continuous ramp: its ends
                items.push_back(textAt(k.rampLabels[0], x, ty, as.keySize - 1.5, 400, kc, "legend"));
                DiagramItem t = textAt(k.rampLabels[1], x + k.ramp.size() * w, ty, as.keySize - 1.5, 400, kc, "legend", 0, true);
                items.push_back(t);
            } else {
                for (size_t i = 0; i < k.rampLabels.size(); ++i) {
                    DiagramItem t = textAt(k.rampLabels[i], 0, ty, as.keySize - 1.5, 400, kc, "legend");
                    t.center.x = x + (i + 1) * w - textWidth(t) / 2;
                    items.push_back(t);
                }
            }
            x += k.ramp.size() * w + 4;
            if (!k.unit.empty()) {
                DiagramItem t = textAt(k.unit, x, y, as.keySize, 400, kc, "legend");
                x += textWidth(t) + 4;
                items.push_back(t);
            }
            x += 8;
            continue;
        }
        }
        DiagramItem t = textAt(k.label, x, y, as.keySize, 400, kc, "legend");
        x += textWidth(t) + 12;
        items.push_back(t);
    }
    // North arrow at the right end, the scale bar left of it.
    const double right = x0 + tile.w - st.caption.x;
    const ON_3dPoint o = c.site.IsValid() ? c.site.Center() : ON_3dPoint::Origin;
    const double rad = north * ON_PI / 180;
    ON_2dVector nd = c.P(o + ON_3dVector(-std::sin(rad), std::cos(rad), 0)) - c.P(o);
    if (nd.Length() < 1e-12) nd = ON_2dVector(0, -1);
    nd.Unitize();
    const ON_2dPoint nc(right - 6, sy + as.swatchHeight / 2 - 2);
    const ON_2dPoint na = nc - nd * (as.northLength / 2), nb = nc + nd * (as.northLength / 2);
    items.push_back(fillItem({arrowShape(na, nb, 0.7, 6, 3.2)}, as.northColor, 1, "legend", "north"));
    {
        DiagramItem n = textAt("N", 0, 0, as.northSize, 500, as.northColor, "legend");
        const ON_2dPoint at = nb + nd * 6;
        n.center = ON_2dPoint(at.x - textWidth(n) / 2, at.y + as.northSize * 0.35);
        // Keep the letter inside the band.
        n.center.y = std::min(std::max(n.center.y, bottom - as.ruleY + as.northSize + 2), bottom - 4);
        items.push_back(n);
    }
    // Scale bar: metres along the ground's x axis as drawn (in an axonometric that is its foreshortened length).
    const double ppm = c.P(o + ON_3dVector(1, 0, 0)).DistanceTo(c.P(o)) / c.mpu;  // drawing units per metre
    if (ppm > 1e-12) {
        const double L = niceStep(as.scaleTargetPx / ppm);
        const double w = L * ppm;
        const double bx1 = right - 26, bx0 = bx1 - w, by = sy + as.swatchHeight / 2;
        const double h = 3;
        const DiagramColor ink = as.scaleBar.color, paper = st.color("paper");
        DiagramItem a = fillItem({{ON_2dPoint(bx0, by - h / 2), ON_2dPoint(bx0 + w / 2, by - h / 2), ON_2dPoint(bx0 + w / 2, by + h / 2), ON_2dPoint(bx0, by + h / 2)}},
                                 ink, 1, "legend", "scale");
        DiagramItem b = fillItem({{ON_2dPoint(bx0 + w / 2, by - h / 2), ON_2dPoint(bx1, by - h / 2), ON_2dPoint(bx1, by + h / 2), ON_2dPoint(bx0 + w / 2, by + h / 2)}},
                                 paper, 1, "legend", "scale");
        b.stroke = true, b.strokeColor = ink, b.width = as.scaleBar.width;
        a.stroke = true, a.strokeColor = ink, a.width = as.scaleBar.width;
        items.push_back(a), items.push_back(b);
        const double ty = by - h / 2 - 3;
        auto label = [&](const std::string& s, double cx) {
            DiagramItem t = textAt(s, 0, ty, as.scaleSize, 400, kc, "legend");
            t.center.x = cx - textWidth(t) / 2;
            items.push_back(t);
        };
        label("0", bx0);
        label(fmt(L / 2), bx0 + w / 2);
        label(fmt(L) + " m", bx1 + 4);
    }
}

std::string defaultTitle(const std::string& kind)
{
    if (kind == "sun") return "SUN  日照";
    if (kind == "hours") return "SUN HOURS  日照时数";
    if (kind == "radiation") return "RADIATION  辐射";
    if (kind == "wind") return "WIND  风";
    if (kind == "sight") return "SIGHT  视线";
    if (kind == "sunlight_code") return "SUNLIGHT CODE  日照标准";
    if (kind == "sunlight_plan") return "WORST FLOOR  最差楼层";
    if (kind == "facade_radiation") return "FACADE RADIATION  立面辐射";
    if (kind == "annual_wind") return "ANNUAL WIND  全年风";
    return "ANALYSIS  分析";
}

std::string defaultCaption(const std::string& kind, bool heatMap = false)
{
    if (heatMap) {  // the plain heat maps: the colours and lines they use (no red arrows, no dashes)
        if (kind == "sun") return "阴影落在地面，曲线是当天的太阳轨迹";
        if (kind == "hours") return "地面直射日照时数，蓝少红多";
        if (kind == "radiation") return "地面全年太阳辐射，蓝少红多";
        if (kind == "wind") return "行人高度的风速，蓝慢红快，黑线是流线";
        if (kind == "sight") return "从视点看目标：绿线看得见，红线被挡住";
        if (kind == "facade_radiation") return "屋顶和立面的全年太阳辐射，蓝少红多";
        if (kind == "annual_wind") return "全年 5% 时间超过的风速，蓝慢红快";
        if (kind == "sunlight_code") return "窗台高度的有效日照：白点达标，红点不足";
        if (kind == "sunlight_plan") return "每栋楼最差的一层；红点所在的那一列有楼层不达标";
        return {};
    }
    if (kind == "sun") return "阴影落在地面，光从太阳一侧进入场地";
    if (kind == "hours") return "地面直射日照时数，颜色越深日照越长";
    if (kind == "radiation") return "地面全年太阳辐射，颜色越深越多";
    if (kind == "wind") return "行人高度的风：流线长而粗处风快，红箭头处风大";
    if (kind == "sight") return "从视点看目标：红虚线是被挡住的部分";
    if (kind == "sunlight_code") return "窗台高度的有效日照：白点达标，红点不足";
    if (kind == "sunlight_plan") return "每栋楼最差的一层；红点所在的那一列有楼层不达标";
    if (kind == "facade_radiation") return "屋顶和立面的全年太阳辐射，越深越多：看光伏和遮阳";
    if (kind == "annual_wind") return "全年行人风舒适度（5% 时间超过的风速）；流线是最常见的风";
    return {};
}

ON_BoundingBox layersBox(const std::vector<AnalysisLayer>& layers)
{
    ON_BoundingBox b;
    for (const auto& l : layers) {
        if (l.type == "sun") continue;  // shadows reach far; the site is the masses or the other layers
        for (const auto& p : l.points) b.Set(p, true);
        for (const auto& r : l.lines)
            for (const auto& p : r) b.Set(p, true);
        for (const auto& r : l.lines2)
            for (const auto& p : r) b.Set(p, true);
    }
    return b;
}

}  // namespace

DiagramSheet buildAnalysisDiagram(const AnalysisRequest& rq)
{
    const DiagramStyle& base = rq.style ? *rq.style : diagramStyle();
    const AnalysisStyle as = analysisStyleFor(base);
    // The diagram engine draws the masses in a tile of the analysis size; this file replaces its band.
    DiagramStyle st = base;
    st.tileWidth = as.width, st.tileHeight = as.height, st.band = as.band;
    st.marginSide = as.marginSide, st.marginTop = as.marginTop, st.marginBottom = as.marginBottom;
    st.columns = 1;
    const int columns = rq.columns > 0 ? rq.columns : std::min<int>(as.columns, std::max<int>(1, int(rq.sheets.size())));
    const int rows = std::max(1, int((rq.sheets.size() + size_t(columns) - 1) / size_t(columns)));
    DiagramSheet out;
    out.style = &base;
    out.width = columns * as.width;
    out.height = rows * as.height;

    ON_BoundingBox masses;
    for (const auto& o : rq.masses)
        if (o.geometry && o.role != "context") o.geometry->GetBoundingBox(masses, true);
    const auto tris = trianglesOf(rq.masses);
    // Card 41F: the solid masses only (the surroundings are see-through wire blocks): what hides the sun path.
    std::vector<DiagramObject> solid;
    for (const auto& o : rq.masses)
        if (o.role.empty() || o.role == "operated" || o.role.rfind("program:", 0) == 0) solid.push_back(o);
    const auto mainTris = trianglesOf(solid);
    // Under a mass: a ray straight up from the point meets one (each mass's own triangles, found by its box).
    struct Cover {
        ON_BoundingBox box;
        std::vector<std::array<ON_3dPoint, 3>> tris;
    };
    auto covers = std::make_shared<std::vector<Cover>>();
    // Card 46B: a thing raised over the ground (a canopy, a membrane, a bridge: its lowest point 2.5 m or more above the
    // ground under it) does not cover the ground: under it is open, its sun hours, radiation and wind are drawn.
    const double raised = 2.5 / std::max(1e-12, rq.metersPerUnit);
    auto isRaised = [&](const DiagramObject& o) {
        if (!o.geometry) return false;
        ON_BoundingBox b;
        o.geometry->GetBoundingBox(b, false);
        if (!b.IsValid()) return false;
        const ON_3dPoint mid = b.Center();
        const double groundZ = rq.groundAt ? rq.groundAt(mid.x, mid.y) : rq.site.IsValid() ? rq.site.m_min.z : masses.IsValid() ? masses.m_min.z : b.m_min.z;
        return b.m_min.z > groundZ + raised;
    };
    for (const auto& o : rq.masses) {
        Cover cv;
        cv.tris = trianglesOf({o});
        if (cv.tris.empty() || !o.geometry || isRaised(o)) continue;
        o.geometry->GetBoundingBox(cv.box, false);
        covers->push_back(std::move(cv));
    }
    const std::function<bool(const ON_3dPoint&)> covered = [covers](const ON_3dPoint& p) {
        for (const Cover& cv : *covers) {
            if (p.x < cv.box.m_min.x || p.x > cv.box.m_max.x || p.y < cv.box.m_min.y || p.y > cv.box.m_max.y || p.z > cv.box.m_max.z) continue;
            if (analysisFirstHit(ON_3dPoint(p.x, p.y, p.z + 1e-3), ON_3dPoint(p.x, p.y, cv.box.m_max.z + 1), cv.tris).IsValid()) return true;
        }
        return false;
    };

    for (size_t si = 0; si < rq.sheets.size(); ++si) {
        const AnalysisSheet& sh = rq.sheets[si];
        std::string kind = sh.kind;
        if (kind.empty() && !sh.layers.empty()) kind = sh.layers.front().type == "field" ? sh.layers.front().quantity : sh.layers.front().type;
        ON_BoundingBox site = rq.site;
        if (!site.IsValid()) site = layersBox(sh.layers);
        if (!site.IsValid() && masses.IsValid()) {
            site = masses;
            const double pad = 0.25 * std::max(site.m_max.x - site.m_min.x, site.m_max.y - site.m_min.y);
            site.m_min.x -= pad, site.m_min.y -= pad, site.m_max.x += pad, site.m_max.y += pad;
        }
        if (!site.IsValid()) site = ON_BoundingBox(ON_3dPoint(-50, -50, 0), ON_3dPoint(50, 50, 0));
        const double ground = site.m_min.z;
        site.m_max.z = site.m_min.z = ground;

        DiagramRequest dr;
        dr.style = &st;
        dr.view.kind = sh.view;
        // The sun behind the drawing: an axonometric looks from a quarter at least 100 degrees round from the sun, so its
        // shadows fall towards the eye and the sun stands in the sky behind (the style's own quarter when it does).
        // Card 42D: an axonometric of the set without a sun of its own (the sun hours beside the sun sheet) looks from the
        // sun sheet's quarter too, so the set reads as one site.
        std::vector<const AnalysisLayer*> suns;
        for (const auto& l : sh.layers) suns.push_back(&l);
        for (const auto& other : rq.sheets)
            if (other.view == DiagramViewKind::Axon)
                for (const auto& l : other.layers) suns.push_back(&l);
        if (sh.view == DiagramViewKind::Axon)
            for (const AnalysisLayer* lp : suns)
                if (const AnalysisLayer& l = *lp; l.type == "sun" && l.sun.IsValid() && l.sun.z > 0) {
                    ON_2dVector sun(l.sun.x, l.sun.y);
                    const ON_3dVector def = st.viewFrom;
                    if (!sun.Unitize()) break;
                    ON_3dVector best = def;
                    double bestTurn = 1e9;
                    for (int q = 0; q < 4; ++q) {
                        const double a = q * ON_PI / 2;
                        const ON_3dVector f(def.x * std::cos(a) - def.y * std::sin(a), def.x * std::sin(a) + def.y * std::cos(a), def.z);
                        ON_2dVector h(f.x, f.y);
                        if (!h.Unitize()) continue;
                        const double apart = std::acos(std::clamp(h * sun, -1.0, 1.0)) * 180 / ON_PI;
                        const double turn = q == 3 ? 1 : q;  // a quarter either way before a half turn
                        if (apart >= 100 && turn < bestTurn) bestTurn = turn, best = f;
                    }
                    dr.view.from = best;
                    break;
                }
        // Card 44G (42D's leftover): sun hours or radiation on the ground in an axonometric from the sun sheet's quarter can
        // have much of the ground behind the buildings. Counted along the eye's direction from the ground's points (those
        // not under a mass); past a quarter hidden, the sheet is drawn in plan (or, when the axonometric was asked for, the
        // notes say the plan shows all of it).
        bool toPlan = false;
        if ((kind == "hours" || kind == "radiation") && sh.view == DiagramViewKind::Axon && !tris.empty()) {
            ON_3dVector eye = dr.view.from.IsValid() ? dr.view.from : st.viewFrom;
            const double reach = 4 * std::max(site.Diagonal().Length(), masses.IsValid() ? masses.Diagonal().Length() : 0.0);
            if (eye.Unitize() && reach > 0) {
                int n = 0, hidden = 0;
                for (const auto& l : sh.layers) {
                    if (l.type != "field") continue;
                    const size_t stride = std::max<size_t>(1, l.points.size() / 400);
                    for (size_t i = 0; i < l.points.size(); i += stride) {
                        const ON_3dPoint p = l.points[i];
                        if (covered(p)) continue;
                        ++n;
                        if (analysisFirstHit(p + eye * (1e-4 * reach), p + eye * reach, tris).IsValid()) ++hidden;
                    }
                }
                const double share = n ? double(hidden) / n : 0;
                if (n >= 20 && share > 0.25) {
                    char b[260];
                    const char* what = kind == "hours" ? "sun hours" : "radiation";
                    if (!sh.viewGiven) {
                        toPlan = true;
                        dr.view.kind = DiagramViewKind::Plan;
                        std::snprintf(b, sizeof b, "%s: in the set's axonometric %d%% of the ground lay behind the buildings, so it is drawn in plan "
                                                   "(view=axon keeps the axonometric)", what, int(std::lround(share * 100)));
                    } else {
                        std::snprintf(b, sizeof b, "%s: in this axonometric %d%% of the ground lies behind the buildings; view=plan shows all of it", what,
                                      int(std::lround(share * 100)));
                    }
                    if (std::find(out.notes.begin(), out.notes.end(), b) == out.notes.end()) out.notes.push_back(b);
                }
            }
        }
        dr.ground = ground;
        dr.metersPerUnit = rq.metersPerUnit;
        DiagramStep step;
        step.legend = false;
        step.objects = rq.masses;
        // Card 46B: on a plan of what happens on the ground (wind, sun hours, radiation), a thing raised over it (a canopy,
        // a membrane: its lowest point 2.5 m up) is an overhead outline, dashed, not a white shape hiding the ground under it.
        if (dr.view.kind == DiagramViewKind::Plan && (kind == "wind" || kind == "annual_wind" || kind == "hours" || kind == "radiation"))
            for (auto& o : step.objects)
                if ((o.role.empty() || o.role == "context") && isRaised(o)) o.role = "previous";
        // The lot line round the analysed ground (card 46B: on the terrain, along it).
        {
            ON_Polyline lot;
            const ON_3dPoint cs[4] = {ON_3dPoint(site.m_min.x, site.m_min.y, ground), ON_3dPoint(site.m_max.x, site.m_min.y, ground),
                                      ON_3dPoint(site.m_max.x, site.m_max.y, ground), ON_3dPoint(site.m_min.x, site.m_max.y, ground)};
            const int per = rq.groundAt ? 24 : 1;
            for (int k = 0; k < 4; ++k)
                for (int q = 0; q < per; ++q) {
                    ON_3dPoint p = cs[k] + (cs[(k + 1) % 4] - cs[k]) * (double(q) / per);
                    if (rq.groundAt) p.z = rq.groundAt(p.x, p.y);
                    lot.Append(p);
                }
            lot.Append(lot[0]);
            step.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(lot), "lot", {}, {}, 0});
        }
        // Card 46B: the terrain's contours inside the site, faint.
        for (size_t i = 0; i < rq.groundLines.size(); ++i) {
            ON_Polyline pl;
            for (const auto& p : rq.groundLines[i])
                if (p.x >= site.m_min.x && p.x <= site.m_max.x && p.y >= site.m_min.y && p.y <= site.m_max.y) pl.Append(p);
                else if (pl.Count() >= 2) {
                    step.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(pl), i < rq.groundMajor.size() && rq.groundMajor[i] ? "contour_major" : "contour", {}, {}, 0});
                    pl.Empty();
                } else {
                    pl.Empty();
                }
            if (pl.Count() >= 2)
                step.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(pl), i < rq.groundMajor.size() && rq.groundMajor[i] ? "contour_major" : "contour", {}, {}, 0});
        }
        // The sun's dome: its sun and horizon as guides so the tile is scaled to hold them (drawn here, not by the engine).
        const ON_3dPoint domeCentre(0.5 * (site.m_min.x + site.m_max.x), 0.5 * (site.m_min.y + site.m_max.y), ground);
        const double domeR = as.dome * std::max(site.m_max.x - site.m_min.x, site.m_max.y - site.m_min.y);
        for (const auto& l : sh.layers)
            if (l.type == "sun") {
                ON_Polyline h;
                for (int k = 0; k <= 32; ++k) {
                    const double a = 2 * ON_PI * k / 32;
                    h.Append(domeCentre + ON_3dVector(std::cos(a), std::sin(a), 0) * domeR);
                }
                step.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(h), "guide", {}, {}, 0});
                ON_3dVector s = l.sun;
                if (s.IsValid() && s.z > 0 && s.Unitize()) {
                    // The sun and its rays: a little way round the sun so the icon fits.
                    const ON_3dPoint sp = domeCentre + s * domeR;
                    ON_Polyline p;
                    p.Append(sp + ON_3dVector(0, 0, 0.12 * domeR));
                    p.Append(sp - ON_3dVector(0, 0, 0.12 * domeR));
                    step.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(p), "guide", {}, {}, 0});
                }
                for (const auto& arc : l.arcs) {
                    ON_Polyline a;
                    const ON_3dPoint c0 = l.centre.IsValid() ? l.centre : ON_3dPoint::Origin;
                    for (const auto& p : arc) {
                        ON_3dVector d = p - c0;
                        if (d.Unitize() && d.z >= 0) a.Append(domeCentre + d * domeR);
                    }
                    if (a.Count() >= 2) step.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(a), "guide", {}, {}, 0});
                }
            }
        dr.steps = {step};
        DiagramSheet one = buildDiagram(dr);
        if (one.tiles.empty()) continue;
        DiagramTile tile = std::move(one.tiles.front());
        // Keep the engine's drawing; drop its band text and the guides that only sized the tile.
        std::vector<DiagramItem> kept;
        for (auto& it : tile.items)
            if (it.layer != "text" && it.layer != "legend" && it.role != "guide") kept.push_back(std::move(it));
        tile.items.swap(kept);

        Ctx c{st, as, one, tile, site, ground, {}, {}, {}, covered};
        c.mpu = rq.metersPerUnit > 0 ? rq.metersPerUnit : 1;
        c.north = rq.north;
        c.groundAt = rq.groundAt;
        for (const auto& l : sh.layers) {
            if (l.type == "sun") drawSun(c, l, sh.heatMap, domeCentre, domeR, &mainTris);
            else if (l.type == "field") {
                const bool hours = l.quantity == "hours";
                const std::string name = hours ? "日照时数" : l.quantity == "radiation" ? "辐射" : l.quantity;
                drawField(c, l.points, l.values, l.thresholds, c.as.rampSun, false, sh.heatMap, l.unit.empty() ? (hours ? "h" : "") : l.unit, name);
            } else if (l.type == "wind") {
                drawWind(c, l, sh.heatMap);
                if (!l.rose.empty()) drawRose(c, l, tile);

            } else if (l.type == "sight") drawSight(c, l, sh.heatMap, tris);
            else if (l.type == "sunlight") drawSunlight(c, l, kind == "sunlight_plan" || sh.view == DiagramViewKind::Plan, tris);
            else if (l.type == "facade") drawFacade(c, l, sh.heatMap, tris);
        }
        // Card 42A: over the masses' faces (after the last face fill), under their outlines and hidden edges.
        if (!c.onMasses.empty()) {
            size_t after = 0;
            for (size_t i = 0; i < tile.items.size(); ++i)
                if (tile.items[i].layer == "fill" || tile.items[i].layer == "overlay") after = i + 1;
            tile.items.insert(tile.items.begin() + std::ptrdiff_t(after), c.onMasses.begin(), c.onMasses.end());
        }
        // Under the masses (after the surroundings), over everything drawn.
        // Ground layers under the surroundings too (their faint white lies over a shadow reaching them).
        const size_t at = 0;
        tile.items.insert(tile.items.begin() + std::ptrdiff_t(at), c.under.begin(), c.under.end());
        tile.items.insert(tile.items.end(), c.over.begin(), c.over.end());
        tile.items.insert(tile.items.end(), c.band.begin(), c.band.end());
        drawBand(c, tile, int(si), sh.title.empty() ? defaultTitle(kind) : sh.title, sh.caption.empty() ? defaultCaption(kind, sh.heatMap) : sh.caption, rq.north);
        // Into its place on the sheet.
        const double dx = double(int(si) % columns) * as.width, dy = double(int(si) / columns) * as.height;
        for (auto& it : tile.items) {
            for (auto& r : it.rings)
                for (auto& p : r) p.x += dx, p.y += dy;
            it.center.x += dx, it.center.y += dy;
        }
        tile.index = int(si);
        tile.plan = toPlan;  // card 44G
        tile.x += dx, tile.y += dy, tile.drawingBottom += dy, tile.viewTo.x += dx, tile.viewTo.y += dy;
        if (out.tiles.empty()) {
            out.scale = one.scale;
            out.viewRight = one.viewRight, out.viewUp = one.viewUp, out.viewForward = one.viewForward, out.viewFrom = one.viewFrom;
        }
        for (auto& n : one.notes)
            if (std::find(out.notes.begin(), out.notes.end(), n) == out.notes.end()) out.notes.push_back(n);
        out.tiles.push_back(std::move(tile));
    }
    return out;
}

DiagramCheck checkAnalysisDiagram(const DiagramSheet& sheet, const AnalysisRequest& rq)
{
    DiagramCheck all;
    for (size_t i = 0; i < sheet.tiles.size(); ++i) {
        DiagramSheet one = sheet;
        one.tiles = {sheet.tiles[i]};
        DiagramRequest r;
        r.style = sheet.style;
        r.view.kind = i < rq.sheets.size() ? rq.sheets[i].view : DiagramViewKind::Axon;
        if (sheet.tiles[i].plan) r.view.kind = DiagramViewKind::Plan;  // card 44G: drawn in plan after all
        const DiagramCheck c = checkDiagram(one, &r);
        all.problems.insert(all.problems.end(), c.problems.begin(), c.problems.end());
        all.textBandClear = all.textBandClear && c.textBandClear;
        all.redOnlyOperated = all.redOnlyOperated && c.redOnlyOperated;
        all.figuresOnGround = all.figuresOnGround && c.figuresOnGround;
    }
    return all;
}

}  // namespace dn

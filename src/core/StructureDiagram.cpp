// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52E: the structure drawn in the diagram grammar (core/StructureDiagram.h).
#include "core/StructureDiagram.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>

#include "core/DiagramAnalysis.h"
#include "core/nodes/Json.h"

namespace dn::structure {

namespace {

struct StyleText {
    const char* name;
    const char* text;
};
const StyleText kStructureStyleTexts[] = {
#include "core/DiagramStructureStylesData.inc"
};

std::string fmt(const char* f, double a)
{
    char b[96];
    std::snprintf(b, sizeof b, f, a);
    return b;
}
std::string fmt2(const char* f, double a, double b2)
{
    char b[128];
    std::snprintf(b, sizeof b, f, a, b2);
    return b;
}
std::string pct(double share) { return fmt(share < 0.095 ? "%.1f%%" : "%.0f%%", share * 100); }

DiagramLine lineFrom(const json::Value* v, const DiagramStyle& st, DiagramLine d)
{
    if (!v || !v->isObject()) return d;
    if (const auto* c = v->get("color"); c && c->isString()) d.color = st.color(c->s);
    d.width = v->num("width", d.width);
    d.opacity = v->num("opacity", d.opacity);
    d.round = v->flag("round", d.round);
    if (const auto* a = v->get("dash"); a && a->isArray()) {
        d.dash.clear();
        for (const auto& x : a->items)
            if (x.isNumber() && x.n > 0) d.dash.push_back(x.n);
        if (d.dash.size() % 2) d.dash.clear();
    }
    return d;
}

DiagramLine solid(const DiagramColor& c, double w, double opacity = 1)
{
    DiagramLine l;
    l.color = c;
    l.width = w;
    l.opacity = opacity;
    l.round = true;
    return l;
}

StructureDrawStyle defaults(const DiagramStyle& st)
{
    StructureDrawStyle s;
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2");
    s.primary = solid(ink, 1.9);
    s.secondary = solid(ink, 0.6, 0.8);
    s.edge = solid(ink, 2.4);
    s.support = solid(ink, 2.2);
    s.cantilever = solid(ink, 2.2);
    s.bracket = solid(ink2, 0.6, 0.8);
    s.behind = solid(ink2, 0.45, 0.28);
    s.stepColor = st.color("op");
    s.supportLine = solid(ink, 2.4);
    s.compression = DiagramColor::parse("#2F5F98");
    s.tension = DiagramColor::parse("#14968F");
    const char* keys[kCurvKinds] = {"positive", "negative", "single", "flat"};
    const char* hex[kCurvKinds] = {"#E7A77F", "#8FB0CF", "#D9C27A", "#C9CCCF"};
    const char* en[kCurvKinds] = {"Dome", "Saddle", "Vault", "Flat"};
    const char* zh[kCurvKinds] = {"穹顶形", "马鞍形", "单曲", "近平"};
    for (int k = 0; k < kCurvKinds; ++k) {
        (void)keys;
        s.regions[k].color = DiagramColor::parse(hex[k]);
        s.regions[k].opacity = 0.55;
        s.regions[k].label = en[k];
        s.regions[k].labelZh = zh[k];
    }
    s.zone = solid(DiagramColor::parse("#9E2A17"), 0.7, 0.9);
    s.cut = solid(ink, 2.6);
    s.foundCut = solid(s.compression, 1.1, 0.95);
    s.skin = st.color("op");
    s.steps = {{"form", "FORM  形态", ""},           {"supports", "SUPPORTS  支座", ""},     {"flow", "FORCE FLOW  受力流线", ""},
               {"primary", "PRIMARY  主结构", ""}, {"secondary", "SECONDARY  次结构", ""}, {"skin", "SKIN  表皮", ""}};
    return s;
}

double len2(const ON_2dPoint& a, const ON_2dPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

DiagramColor colorOf(const ON_Color& c)
{
    return DiagramColor{static_cast<unsigned char>(c.Red()), static_cast<unsigned char>(c.Green()), static_cast<unsigned char>(c.Blue())};
}

}  // namespace

std::optional<StructureDrawStyle> parseStructureDrawStyle(const std::string& text, const DiagramStyle& st, std::string* why)
{
    std::string err;
    const auto parsed = json::parse(text, &err);
    if (!parsed || !parsed->isObject()) {
        if (why) *why = err.empty() ? "not a JSON object" : err;
        return std::nullopt;
    }
    const json::Value& v = *parsed;
    StructureDrawStyle s = defaults(st);
    s.sourceText = text;
    if (const auto* m = v.get("members")) {
        s.primary = lineFrom(m->get("primary"), st, s.primary);
        s.secondary = lineFrom(m->get("secondary"), st, s.secondary);
        s.edge = lineFrom(m->get("edge"), st, s.edge);
        s.support = lineFrom(m->get("support"), st, s.support);
        s.cantilever = lineFrom(m->get("cantilever"), st, s.cantilever);
        s.bracket = lineFrom(m->get("bracket"), st, s.bracket);
        s.behind = lineFrom(m->get("behind"), st, s.behind);
        s.stepColor = st.color(m->str("this_step", "op"));
    }
    if (const auto* p = v.get("supports")) {
        s.triangle = p->num("triangle", s.triangle);
        s.triangleSpacing = p->num("spacing", s.triangleSpacing);
        s.supportLine = lineFrom(p->get("line"), st, s.supportLine);
    }
    if (const auto* f = v.get("flow")) {
        s.compression = st.color(f->str("compression", s.compression.hex()));
        s.tension = st.color(f->str("tension", s.tension.hex()));
        s.flowWidth = f->num("width", s.flowWidth);
        s.flowOpacity = f->num("opacity", s.flowOpacity);
        s.flowSpacing = std::clamp(f->num("spacing", s.flowSpacing), 0.01, 0.3);
        s.flowArrow = f->num("arrow", s.flowArrow);
    }
    if (const auto* r = v.get("regions")) {
        const char* keys[kCurvKinds] = {"positive", "negative", "single", "flat"};
        for (int k = 0; k < kCurvKinds; ++k)
            if (const auto* t = r->get(keys[k])) {
                s.regions[k].color = st.color(t->str("color", s.regions[k].color.hex()));
                s.regions[k].opacity = t->num("opacity", s.regions[k].opacity);
                s.regions[k].label = t->str("label", s.regions[k].label);
                s.regions[k].labelZh = t->str("label_zh", s.regions[k].labelZh);
            }
    }
    if (const auto* d = v.get("deviation")) {
        s.deviationOpacity = d->num("opacity", s.deviationOpacity);
        s.zone = lineFrom(d->get("zone"), st, s.zone);
        s.markSize = d->num("mark_size", s.markSize);
    }
    if (const auto* c = v.get("section")) {
        s.cut = lineFrom(c->get("cut"), st, s.cut);
        s.foundCut = lineFrom(c->get("found"), st, s.foundCut);
        s.cutDot = c->num("member_dot", s.cutDot);
    }
    if (const auto* k = v.get("skin")) {
        s.skin = st.color(k->str("color", "op"));
        s.skinOpacity = k->num("opacity", s.skinOpacity);
    }
    if (const auto* l = v.get("legend")) {
        s.legendSize = l->num("size", s.legendSize);
        s.legendSwatch = l->num("swatch", s.legendSwatch);
        s.bandExtra = l->num("band_extra", s.bandExtra);
    }
    if (const auto* a = v.get("steps"); a && a->isArray()) {
        std::vector<StructureDrawStyle::Step> steps;
        for (const auto& x : a->items) steps.push_back({x.str("key"), x.str("title"), x.str("caption")});
        const char* want[] = {"form", "supports", "flow", "primary", "secondary", "skin"};
        for (const char* w : want)
            if (std::none_of(steps.begin(), steps.end(), [&](const StructureDrawStyle::Step& x) { return x.key == w; })) {
                if (why) *why = std::string("steps: no step '") + w + "'";
                return std::nullopt;
            }
        s.steps = steps;
    }
    return s;
}

const StructureDrawStyle& structureDrawStyle(const DiagramStyle& style)
{
    static std::map<std::string, std::unique_ptr<StructureDrawStyle>> cache;
    auto& slot = cache[style.id];
    if (slot) return *slot;
    const StyleText* own = nullptr;
    const StyleText* lineage = nullptr;
    for (const auto& t : kStructureStyleTexts) {
        if (style.id == t.name) own = &t;
        if (std::string(t.name) == "lineage") lineage = &t;
    }
    if (!own) own = lineage;
    if (own)
        if (auto s = parseStructureDrawStyle(own->text, style)) {
            slot = std::make_unique<StructureDrawStyle>(*s);
            return *slot;
        }
    slot = std::make_unique<StructureDrawStyle>(defaults(style));
    return *slot;
}

const std::vector<std::string>& structureDiagramKinds()
{
    static const std::vector<std::string> k = {"steps", "axon", "section", "plan", "views", "compare"};
    return k;
}

bool membersInside(Grid g)
{
    return g == Grid::Frame || g == Grid::CoreTruss || g == Grid::Suspended || g == Grid::Trusses || g == Grid::SpaceFrame;
}

// ---------------------------------------------------------------- force lines

namespace {

struct Net {
    const ON_Mesh* design = nullptr;
    std::vector<ON_2dPoint> p;   // plan
    std::vector<double> z;       // the found heights
    std::vector<std::array<int, 3>> t;
    std::vector<std::array<int, 3>> nbr;  // the triangle across each edge (edge k: corners k, k+1); -1 none
    std::vector<ON_2dVector> grad;        // of the found height, per point
    std::vector<std::array<double, 3>> hess;  // H = [[a, b], [b, c]]
    std::vector<char> held;
    std::vector<char> good;               // a fit was possible here
    double size = 1;
};

Net netOf(const FunicularResult& f)
{
    Net n;
    n.design = &f.design;
    const int nv = f.design.m_V.Count();
    n.p.resize(size_t(nv));
    n.z.resize(size_t(nv));
    ON_BoundingBox box;
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint d = f.design.Vertex(i);
        n.p[size_t(i)] = ON_2dPoint(d.x, d.y);
        n.z[size_t(i)] = i < f.found.m_V.Count() ? f.found.Vertex(i).z : d.z;
        box.Set(d, true);
    }
    n.size = std::max(1e-9, std::max(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y));
    n.held.assign(size_t(nv), 0);
    for (size_t i = 0; i < f.fixed.size() && i < size_t(nv); ++i) n.held[i] = f.fixed[i];
    std::map<std::pair<int, int>, std::pair<int, int>> edges;  // (lo, hi) -> (triangle, its edge)
    for (int i = 0; i < f.design.m_F.Count(); ++i) {
        const ON_MeshFace& fc = f.design.m_F[i];
        n.t.push_back({fc.vi[0], fc.vi[1], fc.vi[2]});
    }
    n.nbr.assign(n.t.size(), {-1, -1, -1});
    for (size_t ti = 0; ti < n.t.size(); ++ti)
        for (int k = 0; k < 3; ++k) {
            const int a = n.t[ti][size_t(k)], b = n.t[ti][size_t((k + 1) % 3)];
            const auto key = std::make_pair(std::min(a, b), std::max(a, b));
            auto it = edges.find(key);
            if (it == edges.end()) {
                edges[key] = {int(ti), k};
            } else {
                n.nbr[ti][size_t(k)] = it->second.first;
                n.nbr[size_t(it->second.first)][size_t(it->second.second)] = int(ti);
            }
        }
    // Per point: a quadratic fitted to the found heights of its two rings, in plan: gradient and Hessian.
    std::vector<std::vector<int>> ring(static_cast<size_t>(nv));
    for (const auto& tr : n.t)
        for (int k = 0; k < 3; ++k) ring[size_t(tr[size_t(k)])].push_back(tr[size_t((k + 1) % 3)]), ring[size_t(tr[size_t(k)])].push_back(tr[size_t((k + 2) % 3)]);
    for (auto& r : ring) {
        std::sort(r.begin(), r.end());
        r.erase(std::unique(r.begin(), r.end()), r.end());
    }
    n.grad.assign(size_t(nv), ON_2dVector(0, 0));
    n.hess.assign(size_t(nv), {0, 0, 0});
    n.good.assign(size_t(nv), 0);
    for (int i = 0; i < nv; ++i) {
        std::set<int> two(ring[size_t(i)].begin(), ring[size_t(i)].end());
        for (int j : ring[size_t(i)])
            for (int k : ring[size_t(j)]) two.insert(k);
        two.erase(i);
        if (two.size() < 6) continue;
        // Least squares: dz = b dx + c dy + d dx² + e dx dy + f dy² (through the point itself), scaled by the spread.
        double h = 0;
        for (int j : two) h = std::max(h, len2(n.p[size_t(j)], n.p[size_t(i)]));
        if (h <= 1e-12 * n.size) continue;
        double A[5][5] = {}, B[5] = {};
        for (int j : two) {
            const double dx = (n.p[size_t(j)].x - n.p[size_t(i)].x) / h, dy = (n.p[size_t(j)].y - n.p[size_t(i)].y) / h;
            const double dz = (n.z[size_t(j)] - n.z[size_t(i)]) / h;
            const double r[5] = {dx, dy, dx * dx, dx * dy, dy * dy};
            for (int a = 0; a < 5; ++a) {
                B[a] += r[a] * dz;
                for (int b = 0; b < 5; ++b) A[a][b] += r[a] * r[b];
            }
        }
        // Gaussian elimination with partial pivoting; a near-singular fit (a point on a vertical wall in plan) is left out.
        int piv[5] = {0, 1, 2, 3, 4};
        bool ok = true;
        double M[5][6];
        for (int a = 0; a < 5; ++a) {
            for (int b = 0; b < 5; ++b) M[a][b] = A[a][b];
            M[a][5] = B[a];
        }
        double scale = 0;
        for (int a = 0; a < 5; ++a) scale = std::max(scale, std::fabs(M[a][a]));
        for (int c = 0; c < 5 && ok; ++c) {
            int best = c;
            for (int r = c + 1; r < 5; ++r)
                if (std::fabs(M[r][c]) > std::fabs(M[best][c])) best = r;
            if (std::fabs(M[best][c]) < 1e-9 * std::max(scale, 1e-12)) {
                ok = false;
                break;
            }
            if (best != c)
                for (int k = 0; k < 6; ++k) std::swap(M[c][k], M[best][k]);
            for (int r = 0; r < 5; ++r) {
                if (r == c) continue;
                const double q = M[r][c] / M[c][c];
                for (int k = c; k < 6; ++k) M[r][k] -= q * M[c][k];
            }
        }
        (void)piv;
        if (!ok) continue;
        double x[5];
        for (int a = 0; a < 5; ++a) x[a] = M[a][5] / M[a][a];
        n.grad[size_t(i)] = ON_2dVector(x[0], x[1]);  // dz/dx in plan (h cancels for the gradient)
        n.hess[size_t(i)] = {2 * x[2] / h, x[3] / h, 2 * x[4] / h};
        n.good[size_t(i)] = 1;
    }
    return n;
}

// Barycentric coordinates of q in plan triangle t.
bool bary(const Net& n, int t, const ON_2dPoint& q, double w[3])
{
    const ON_2dPoint &a = n.p[size_t(n.t[size_t(t)][0])], &b = n.p[size_t(n.t[size_t(t)][1])], &c = n.p[size_t(n.t[size_t(t)][2])];
    const double d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::fabs(d) < 1e-14 * n.size * n.size) return false;
    w[0] = ((b.y - c.y) * (q.x - c.x) + (c.x - b.x) * (q.y - c.y)) / d;
    w[1] = ((c.y - a.y) * (q.x - c.x) + (a.x - c.x) * (q.y - c.y)) / d;
    w[2] = 1 - w[0] - w[1];
    return true;
}

// The triangle holding q, walking from `t` across edges; -1 when q is off the net (or across a vertical part).
int locate(const Net& n, int t, const ON_2dPoint& q, double w[3])
{
    for (int step = 0; step < 64 && t >= 0; ++step) {
        if (!bary(n, t, q, w)) return -1;
        int worst = -1;
        double lo = -1e-9;
        for (int k = 0; k < 3; ++k)
            if (w[k] < lo) lo = w[k], worst = k;
        if (worst < 0) return t;
        // Corner `worst` is opposite the edge (worst+1, worst+2), which is edge index (worst+1)%3.
        t = n.nbr[size_t(t)][size_t((worst + 1) % 3)];
    }
    return -1;
}

struct Field {
    int kind = 0;  // 0: up the found surface (ascent); 1: the arching direction; 2: the hanging direction
};

// The field at q (in triangle t with weights w), aligned with `ref` for the direction fields (or with the first corner's
// when there is none yet). False where it fades or a corner has no fit.
bool fieldAt(const Net& n, const Field& fld, int t, const double w[3], const ON_2dVector& ref, ON_2dVector& out, double* strength = nullptr)
{
    ON_2dVector acc(0, 0), local = ref;
    double s = 0;
    for (int k = 0; k < 3; ++k) {
        const int v = n.t[size_t(t)][size_t(k)];
        if (!n.good[size_t(v)]) return false;
        ON_2dVector d;
        double mag = 0;
        if (fld.kind == 0) {
            d = n.grad[size_t(v)];
            mag = d.Length();
        } else {
            const auto& H = n.hess[size_t(v)];
            const double tr = H[0] + H[2], det = H[0] * H[2] - H[1] * H[1];
            const double disc = std::sqrt(std::max(0.0, tr * tr / 4 - det));
            const double l1 = tr / 2 - disc, l2 = tr / 2 + disc;  // l1 the more negative (curving down)
            const double lam = fld.kind == 1 ? l1 : l2;
            if (fld.kind == 1 ? lam >= 0 : lam <= 0) return false;
            ON_2dVector e = std::fabs(H[1]) > 1e-15 ? ON_2dVector(lam - H[2], H[1])
                                                    : (std::fabs(H[0] - lam) < std::fabs(H[2] - lam) ? ON_2dVector(1, 0) : ON_2dVector(0, 1));
            if (!e.Unitize()) return false;
            if (local.Length() == 0) local = e;
            if (e * local < 0) e = -e;
            d = e;
            mag = std::fabs(l2 - l1);
        }
        acc += w[k] * d;
        s += w[k] * mag;
    }
    if (strength) *strength = s;
    const double L = acc.Length();
    if (L < 1e-12) return false;
    out = acc / L;
    return true;
}

struct Hash {
    double cell;
    std::unordered_map<long long, std::vector<std::pair<ON_2dPoint, int>>> m;
    long long key(const ON_2dPoint& p) const
    {
        const long long i = (long long)std::floor(p.x / cell), j = (long long)std::floor(p.y / cell);
        return (i << 32) ^ (j & 0xffffffffLL);
    }
    void add(const ON_2dPoint& p, int line) { m[key(p)].push_back({p, line}); }
    bool near(const ON_2dPoint& p, double d, int skipLine) const
    {
        const long long i0 = (long long)std::floor(p.x / cell), j0 = (long long)std::floor(p.y / cell);
        for (long long i = i0 - 1; i <= i0 + 1; ++i)
            for (long long j = j0 - 1; j <= j0 + 1; ++j) {
                auto it = m.find((i << 32) ^ (j & 0xffffffffLL));
                if (it == m.end()) continue;
                for (const auto& [q, l] : it->second)
                    if (l != skipLine && len2(p, q) < d) return true;
            }
        return false;
    }
};

struct Traced {
    std::vector<ON_2dPoint> plan;
    std::vector<int> tri;
    std::vector<std::array<double, 3>> w;
    bool endsHeld = false;  // reached a support or the net's edge (not stopped by another line)
};

// One way from (t, q) along the field (sign +1 / -1; for the gradient, +1 is uphill).
Traced trace(const Net& n, const Field& fld, int t, ON_2dPoint q, double sign, double h, double dsep, const Hash& hash, int line,
             const std::function<bool(const ON_2dPoint&, double)>& nearHeld, double spacing)
{
    Traced out;
    double w[3];
    if ((t = locate(n, t, q, w)) < 0) return out;
    const bool stopAtHeld = !(fld.kind == 0 && sign > 0);
    ON_2dVector ref(0, 0);
    const int maxSteps = int(6 * n.size / h) + 10;
    double total = 0;
    for (int s = 0; s < maxSteps; ++s) {
        out.plan.push_back(q);
        out.tri.push_back(t);
        out.w.push_back({w[0], w[1], w[2]});
        ON_2dVector dir;
        double strength = 0;
        if (!fieldAt(n, fld, t, w, ref, dir, &strength)) break;
        if (fld.kind == 0) {
            if (strength < 0.004) break;  // the flat top: the lines meet there
            dir = dir * sign;
        } else if (ref.Length() == 0) {
            dir = dir * sign;
        }
        const ON_2dPoint mid = q + dir * (h / 2);
        double wm[3];
        const int tm = locate(n, t, mid, wm);
        if (tm < 0) {
            out.endsHeld = true;
            break;
        }
        ON_2dVector d2;
        if (!fieldAt(n, fld, tm, wm, fld.kind == 0 ? ON_2dVector(0, 0) : dir, d2)) break;
        if (fld.kind == 0) d2 = d2 * sign;
        if (dir * d2 < 0.5) break;  // turning too sharply
        const ON_2dPoint next = q + d2 * h;
        double wn[3];
        const int tn = locate(n, tm, next, wn);
        if (tn < 0) {
            out.endsHeld = true;
            break;
        }
        const bool atHeld = stopAtHeld && nearHeld(next, 0.6 * h);
        // Lines may run together into a support; elsewhere they keep apart.
        if (total > 2 * h && hash.near(next, dsep, line) && !nearHeld(next, 1.5 * spacing)) break;
        total += h;
        q = next, t = tn;
        w[0] = wn[0], w[1] = wn[1], w[2] = wn[2];
        ref = d2;
        if (atHeld) {
            out.plan.push_back(q);
            out.tri.push_back(t);
            out.w.push_back({w[0], w[1], w[2]});
            out.endsHeld = true;
            break;
        }
    }
    return out;
}

}  // namespace

std::vector<ForceLine> forceLines(const FunicularResult& f, double spacing)
{
    std::vector<ForceLine> out;
    if (!f.ok || f.design.m_F.Count() == 0 || f.design.m_V.Count() != f.found.m_V.Count()) return out;
    const Net n = netOf(f);
    if (spacing <= 0) spacing = 0.06 * n.size;
    const double h = spacing / 5, dsep = 0.5 * spacing;
    // Held points (supports), for lines that run into them.
    Hash heldHash{spacing};
    for (size_t i = 0; i < n.held.size(); ++i)
        if (n.held[i]) heldHash.add(n.p[i], -1);
    auto nearHeld = [&](const ON_2dPoint& q, double d) { return heldHash.near(q, d + 1e-9 * n.size, -2); };
    // Seeds: a grid in plan, lowest found height first (so lines start at the supports and run up).
    struct Seed {
        ON_2dPoint q;
        int t;
        double z;
    };
    std::vector<Seed> seeds;
    {
        ON_BoundingBox b;
        for (const auto& p : n.p) b.Set(ON_3dPoint(p.x, p.y, 0), true);
        const double g = 0.5 * spacing;
        int hint = 0;
        for (double x = b.m_min.x + g / 2; x < b.m_max.x; x += g)
            for (double y = b.m_min.y + g / 2; y < b.m_max.y; y += g) {
                double w[3];
                int t = -1;
                // Try the last triangle found first, then a few far ones.
                if (!n.t.empty()) t = locate(n, hint, ON_2dPoint(x, y), w);
                if (t < 0)
                    for (size_t k = 0; k < n.t.size() && t < 0; k += std::max<size_t>(1, n.t.size() / 40)) t = locate(n, int(k), ON_2dPoint(x, y), w);
                if (t < 0) continue;
                hint = t;
                double z = 0;
                for (int k = 0; k < 3; ++k) z += w[k] * n.z[size_t(n.t[size_t(t)][size_t(k)])];
                seeds.push_back({ON_2dPoint(x, y), t, z});
            }
        std::sort(seeds.begin(), seeds.end(), [](const Seed& a, const Seed& b) { return a.z < b.z; });
    }
    std::vector<Field> fields;
    if (f.tension) fields = {Field{1}, Field{2}};
    else fields = {Field{0}};
    for (const Field& fld : fields) {
        Hash hash{dsep};
        int made = 0;
        for (const Seed& s : seeds) {
            if (made > 400) break;
            if (hash.near(s.q, 0.9 * spacing, -1)) continue;
            // Both ways from the seed, joined: up then (reversed) down.
            const int id = made;
            Traced a = trace(n, fld, s.t, s.q, +1, h, dsep, hash, id, nearHeld, spacing);
            Traced b = trace(n, fld, s.t, s.q, -1, h, dsep, hash, id, nearHeld, spacing);
            std::vector<ON_2dPoint> plan;
            std::vector<int> tri;
            std::vector<std::array<double, 3>> w;
            for (size_t i = a.plan.size(); i-- > 0;) plan.push_back(a.plan[i]), tri.push_back(a.tri[i]), w.push_back(a.w[i]);
            for (size_t i = 1; i < b.plan.size(); ++i) plan.push_back(b.plan[i]), tri.push_back(b.tri[i]), w.push_back(b.w[i]);
            double L = 0;
            for (size_t i = 1; i < plan.size(); ++i) L += len2(plan[i - 1], plan[i]);
            if (L < 1.2 * spacing) continue;
            for (const ON_2dPoint& q : plan) hash.add(q, id);
            ForceLine fl;
            fl.tension = fld.kind == 2;
            fl.reachesSupport = b.endsHeld;
            for (size_t i = 0; i < plan.size(); ++i) {
                ON_3dPoint p(0, 0, 0);
                for (int k = 0; k < 3; ++k) p += w[i][size_t(k)] * ON_3dVector(f.design.Vertex(n.t[size_t(tri[i])][size_t(k)]));
                fl.points.push_back(p);
            }
            // Compression lines go top -> support: `a` went up, so the joined line starts at the top already.
            out.push_back(std::move(fl));
            ++made;
        }
    }
    return out;
}

// ---------------------------------------------------------------- the drawing

namespace {

// Hiding: the form's triangles in the view's frame, binned in a grid; a point is hidden when a triangle covers it nearer
// the eye (by more than `eps`).
struct Hider {
    ON_3dVector right, up, fwd;
    double cell = 1, eps = 0, minU = 0, minV = 0;
    int nu = 1, nv = 1;
    struct T {
        ON_2dPoint a, b, c;
        double da, db, dc;
    };
    std::vector<T> tris;
    std::vector<std::vector<int>> grid;
    std::function<bool(const ON_3dPoint&)> keep;  // a section keeps only one side
    bool any() const { return !tris.empty(); }
    void build(const std::vector<std::array<ON_3dPoint, 3>>& src, double size)
    {
        tris.clear();
        double u0 = 1e300, v0 = 1e300, u1 = -1e300, v1 = -1e300;
        for (const auto& t : src) {
            if (keep && !keep((t[0] + t[1] + t[2]) / 3)) continue;
            T x{ON_2dPoint(right * ON_3dVector(t[0]), up * ON_3dVector(t[0])), ON_2dPoint(right * ON_3dVector(t[1]), up * ON_3dVector(t[1])),
                ON_2dPoint(right * ON_3dVector(t[2]), up * ON_3dVector(t[2])), fwd * ON_3dVector(t[0]), fwd * ON_3dVector(t[1]), fwd * ON_3dVector(t[2])};
            for (const auto& p : {x.a, x.b, x.c}) u0 = std::min(u0, p.x), v0 = std::min(v0, p.y), u1 = std::max(u1, p.x), v1 = std::max(v1, p.y);
            tris.push_back(x);
        }
        if (tris.empty()) return;
        eps = 0.01 * size;
        const int n = int(std::clamp(std::sqrt(double(tris.size())) * 1.5, 4.0, 160.0));
        cell = std::max((u1 - u0), (v1 - v0)) / n + 1e-12;
        minU = u0, minV = v0;
        nu = int((u1 - u0) / cell) + 1, nv = int((v1 - v0) / cell) + 1;
        grid.assign(size_t(nu * nv), {});
        for (size_t i = 0; i < tris.size(); ++i) {
            const T& x = tris[i];
            const int i0 = int((std::min({x.a.x, x.b.x, x.c.x}) - minU) / cell), i1 = int((std::max({x.a.x, x.b.x, x.c.x}) - minU) / cell);
            const int j0 = int((std::min({x.a.y, x.b.y, x.c.y}) - minV) / cell), j1 = int((std::max({x.a.y, x.b.y, x.c.y}) - minV) / cell);
            for (int a = std::max(0, i0); a <= std::min(nu - 1, i1); ++a)
                for (int b = std::max(0, j0); b <= std::min(nv - 1, j1); ++b) grid[size_t(b * nu + a)].push_back(int(i));
        }
    }
    bool hidden(const ON_3dPoint& p) const
    {
        if (tris.empty()) return false;
        const double u = right * ON_3dVector(p), v = up * ON_3dVector(p), d = fwd * ON_3dVector(p);
        const int i = int((u - minU) / cell), j = int((v - minV) / cell);
        if (i < 0 || j < 0 || i >= nu || j >= nv) return false;
        for (int k : grid[size_t(j * nu + i)]) {
            const T& x = tris[size_t(k)];
            const double den = (x.b.y - x.c.y) * (x.a.x - x.c.x) + (x.c.x - x.b.x) * (x.a.y - x.c.y);
            if (std::fabs(den) < 1e-18) continue;
            const double w0 = ((x.b.y - x.c.y) * (u - x.c.x) + (x.c.x - x.b.x) * (v - x.c.y)) / den;
            const double w1 = ((x.c.y - x.a.y) * (u - x.c.x) + (x.a.x - x.c.x) * (v - x.c.y)) / den;
            const double w2 = 1 - w0 - w1;
            if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
            const double dt = w0 * x.da + w1 * x.db + w2 * x.dc;
            if (dt < d - eps) return true;
        }
        return false;
    }
};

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
DiagramItem fillItem(std::vector<std::vector<ON_2dPoint>> rings, const DiagramColor& c, double opacity, const std::string& layer, const std::string& role)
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
DiagramItem textAt(const std::string& text, double size, double weight, const DiagramColor& c, const ON_2dPoint& at, const std::string& layer,
                   bool anchorEnd = false)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Text;
    it.layer = layer;
    it.text = text;
    it.center = at;
    it.size = size;
    it.weight = weight;
    it.fill = true;
    it.fillColor = c;
    it.anchorEnd = anchorEnd;
    return it;
}

// Points along a polyline no further apart than `step` (model units).
std::vector<ON_3dPoint> dense(const std::vector<ON_3dPoint>& pts, double step)
{
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i == 0) {
            out.push_back(pts[0]);
            continue;
        }
        const double L = pts[i - 1].DistanceTo(pts[i]);
        const int n = std::max(1, int(std::ceil(L / step)));
        for (int k = 1; k <= n; ++k) out.push_back(pts[i - 1] + (pts[i] - pts[i - 1]) * (double(k) / n));
    }
    return out;
}

struct Ctx {
    const DiagramSheet* sheet = nullptr;
    const DiagramTile* tile = nullptr;
    Hider hider;
    bool seeThrough = false;
    double size = 1;
    std::function<bool(const ON_3dPoint&)> keep;  // section: kept side
    std::vector<DiagramItem> under, over;  // tints under the lines; lines and marks over
    StructureDiagramInfo* info = nullptr;
    ON_2dPoint at(const ON_3dPoint& p) const { return sheet->project(*tile, p); }
};

// A polyline drawn where it is in sight with `seen`, behind the form with `behind` (or not at all).
void drawRuns(Ctx& c, const std::vector<ON_3dPoint>& pts, const DiagramLine& seen, const DiagramLine* behind, const std::string& role, bool hide = true)
{
    if (pts.size() < 2) return;
    const auto d = dense(pts, c.size / 140);
    // Each point: -1 cut away (a section), 0 in sight, 1 behind the form. A member lies on the form, so near the
    // silhouette its points flicker in and out of sight with the mesh's facets: runs shorter than a few points take
    // their neighbours' state (no dashed look).
    std::vector<int> state(d.size());
    for (size_t i = 0; i < d.size(); ++i)
        state[i] = c.keep && !c.keep(d[i]) ? -1 : (hide && !c.seeThrough && c.hider.hidden(d[i]) ? 1 : 0);
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < d.size();) {
            size_t j = i;
            while (j < d.size() && state[j] == state[i]) ++j;
            const bool shortRun = j - i < 4 && state[i] >= 0 && (i > 0 || j < d.size());
            if (shortRun) {
                const int other = i > 0 ? state[i - 1] : state[j];
                if (other >= 0)
                    for (size_t k = i; k < j; ++k) state[k] = other;
            }
            i = j;
        }
    std::vector<ON_2dPoint> run;
    int cur = -2;
    auto flush = [&] {
        if (run.size() >= 2) {
            if (cur == 0) c.over.push_back(lineItem(run, seen, "structure", role));
            else if (cur == 1 && behind) {
                c.under.push_back(lineItem(run, *behind, "structure_behind", role));
                if (c.info) ++c.info->behind;
            }
        }
        run.clear();
    };
    for (size_t i = 0; i < d.size(); ++i) {
        if (state[i] != cur) {
            const bool join = !run.empty() && state[i] >= 0 && cur >= 0;
            const ON_2dPoint last = join ? run.back() : ON_2dPoint::Origin;
            flush();
            if (join) run.push_back(last);
            cur = state[i];
        }
        if (cur >= 0) run.push_back(c.at(d[i]));
    }
    flush();
}

// The form's horizontal sections, faint: what makes a white curved roof read as curved in the grammar's flat tones.
void formLines(Ctx& c, const std::vector<std::array<ON_3dPoint, 3>>& tris, const DiagramLine& l, int levels)
{
    if (tris.empty() || levels < 1) return;
    double z0 = 1e300, z1 = -1e300;
    for (const auto& t : tris)
        for (const auto& p : t) z0 = std::min(z0, p.z), z1 = std::max(z1, p.z);
    if (z1 - z0 < 1e-9 * c.size) return;
    for (int k = 1; k <= levels; ++k) {
        const double z = z0 + (z1 - z0) * k / (levels + 1);
        for (const auto& t : tris) {
            std::vector<ON_3dPoint> xs;
            for (int e = 0; e < 3; ++e) {
                const ON_3dPoint &a = t[size_t(e)], &b = t[size_t((e + 1) % 3)];
                if ((a.z < z) != (b.z < z)) xs.push_back(a + (b - a) * ((z - a.z) / (b.z - a.z)));
            }
            if (xs.size() != 2) continue;
            const ON_3dPoint mid = (xs[0] + xs[1]) / 2;
            if ((c.keep && !c.keep(mid)) || (!c.seeThrough && c.hider.hidden(mid))) continue;
            c.under.push_back(lineItem({c.at(xs[0]), c.at(xs[1])}, l, "form_line", "form_line"));
        }
    }
}

// Visible triangles of meshes as polygons over the faces (the union of the triangles in sight, edge loops).
void tint(Ctx& c, const ON_Mesh& m, const DiagramColor& col, double opacity, const std::string& role)
{
    if (m.m_F.Count() == 0) return;
    // Weld by position (the clipped meshes repeat points along their cuts).
    std::map<std::array<long long, 3>, int> weld;
    std::vector<ON_3dPoint> pts;
    const double q = c.size * 1e-6;
    std::vector<int> map(size_t(m.m_V.Count()));
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p = m.Vertex(i);
        const std::array<long long, 3> k{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
        auto it = weld.find(k);
        if (it == weld.end()) {
            weld[k] = int(pts.size());
            map[size_t(i)] = int(pts.size());
            pts.push_back(p);
        } else {
            map[size_t(i)] = it->second;
        }
    }
    std::map<std::pair<int, int>, int> count;
    auto addTri = [&](int a, int b, int d) {
        for (auto [x, y] : {std::pair{a, b}, std::pair{b, d}, std::pair{d, a}}) ++count[{std::min(x, y), std::max(x, y)}];
    };
    int shown = 0;
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const int a = map[size_t(f.vi[0])], b = map[size_t(f.vi[1])], d = map[size_t(f.vi[2])];
        if (a == b || b == d || a == d) continue;
        const ON_3dPoint cen = (pts[size_t(a)] + pts[size_t(b)] + pts[size_t(d)]) / 3;
        if (c.keep && !c.keep(cen)) continue;
        if (c.hider.hidden(cen)) continue;
        addTri(a, b, d);
        ++shown;
    }
    if (!shown) return;
    // Boundary edges (used once) chained into loops.
    std::map<int, std::vector<int>> adj;
    for (const auto& [e, k] : count)
        if (k == 1) adj[e.first].push_back(e.second), adj[e.second].push_back(e.first);
    std::set<std::pair<int, int>> used;
    std::vector<std::vector<ON_2dPoint>> rings;
    for (const auto& [start, ns] : adj) {
        for (int first : ns) {
            if (used.count({std::min(start, first), std::max(start, first)})) continue;
            std::vector<int> loop{start};
            int prev = start, cur = first;
            used.insert({std::min(start, first), std::max(start, first)});
            for (int guard = 0; guard < 200000 && cur != start; ++guard) {
                loop.push_back(cur);
                int next = -1;
                for (int x : adj[cur])
                    if (x != prev && !used.count({std::min(cur, x), std::max(cur, x)})) {
                        next = x;
                        break;
                    }
                if (next < 0) break;
                used.insert({std::min(cur, next), std::max(cur, next)});
                prev = cur, cur = next;
            }
            if (loop.size() < 3) continue;
            std::vector<ON_2dPoint> ring;
            for (int v : loop) ring.push_back(c.at(pts[size_t(v)]));
            rings.push_back(std::move(ring));
        }
    }
    if (rings.empty()) return;
    c.under.push_back(fillItem(std::move(rings), col, opacity, "tint", role));
    if (c.info) ++c.info->tinted;
}

// A small solid triangle under a point of the sheet (its tip at the point).
DiagramItem triangleAt(const ON_2dPoint& tip, double side, const DiagramColor& col, double opacity, const std::string& role)
{
    const double h = side * 0.866;
    return fillItem({{tip, ON_2dPoint(tip.x + side / 2, tip.y + h), ON_2dPoint(tip.x - side / 2, tip.y + h)}}, col, opacity, "support", role);
}

ON_BoundingBox boxOf(const std::vector<std::shared_ptr<const ON_Geometry>>& forms)
{
    ON_BoundingBox b;
    for (const auto& g : forms)
        if (g) g->GetBoundingBox(b, true);
    return b;
}

enum class Show { Ink, Step, None };

struct TileSpec {
    std::string title, caption;
    bool regions = false, deviation = false, flow = false, skin = false, zones = false;
    Show supports = Show::Ink, primary = Show::Ink, secondary = Show::Ink;
    bool seeThrough = false;
    bool thin = false;  // members drawn thin (the skin tile: the skin leads)
    std::vector<std::pair<std::string, DiagramColor>> legend;  // label, swatch colour
    std::vector<std::pair<std::string, int>> legendKind;       // "line" / "fill" / "tri"
};

struct Inputs {
    const Result* read = nullptr;
    const FunicularResult* fun = nullptr;
    const LayoutResult* lay = nullptr;
    std::vector<ForceLine> flow;
};

const std::vector<SupportGroup>* supportsOf(const Inputs& in)
{
    if (in.read && !in.read->supports.empty()) return &in.read->supports;
    if (in.lay && !in.lay->read.supports.empty()) return &in.lay->read.supports;
    if (in.fun && !in.fun->read.supports.empty()) return &in.fun->read.supports;
    return nullptr;
}
const Result* readOf(const Inputs& in)
{
    if (in.read && in.read->ok) return in.read;
    if (in.lay && in.lay->read.ok) return &in.lay->read;
    if (in.fun && in.fun->read.ok) return &in.fun->read;
    return nullptr;
}

const DiagramLine& memberLine(const StructureDrawStyle& ss, Role r)
{
    switch (r) {
    case Role::Primary: return ss.primary;
    case Role::Secondary: return ss.secondary;
    case Role::Edge: return ss.edge;
    case Role::Support: return ss.support;
    case Role::Cantilever: return ss.cantilever;
    case Role::Bracket: return ss.bracket;
    }
    return ss.primary;
}
bool isPrimaryRole(Role r) { return r == Role::Primary || r == Role::Edge || r == Role::Support || r == Role::Cantilever; }

// Draws one sheet: the form by the engine, then the overlays for each tile.
DiagramSheet drawSheet(const std::vector<std::shared_ptr<const ON_Geometry>>& forms, const Inputs& in, const std::vector<TileSpec>& specs,
                       DiagramView view, const DiagramStyle& base, const StructureDrawStyle& ss, double mpu, bool zh, int columns,
                       double tileScale, StructureDiagramInfo* info)
{
    // The engine's style: no hidden edges at all (black or grey dashes would read as the step before), the band a little
    // taller for the legend row.
    DiagramStyle st = base;
    st.hiddenEdges = "none";
    st.ruleHiddenEdges = false;
    st.tileWidth *= tileScale;
    st.tileHeight *= tileScale;
    st.band += ss.bandExtra;
    st.columns = columns;
    const ON_BoundingBox fbox = boxOf(forms);
    const double size = std::max(1e-9, fbox.IsValid() ? fbox.Diagonal().Length() : 1.0);
    DiagramRequest dr;
    dr.style = &st;
    dr.view = view;
    dr.columns = columns;
    dr.metersPerUnit = mpu;
    dr.ground = fbox.IsValid() ? fbox.m_min.z : 0;
    // The structure reaches past the form (masts, piers, a cantilever truss): an extent the engine fits to.
    ON_BoundingBox all = fbox;
    if (in.lay)
        for (const Member& m : in.lay->members) all.Union(m.line.BoundingBox());
    // A caption longer than the tile loses its last clauses (", ..."), so it never runs into the next tile.
    auto fit = [&](std::string t) {
        const double budget = st.tileWidth - 2 * base.caption.x;
        auto width = [&](const std::string& x) {
            double w = 0;
            for (unsigned char ch : x)
                if (ch < 0x80) w += 0.6 * base.caption.size;
                else if (ch >= 0xC0) w += 1.0 * base.caption.size;
            return w;
        };
        while (width(t) > budget) {
            size_t cut = std::string::npos;
            for (const char* sep : {", ", "; ", "，", "；"})
                if (const size_t at = t.rfind(sep); at != std::string::npos && (cut == std::string::npos || at > cut)) cut = at;
            if (cut == std::string::npos || cut == 0) break;
            t = t.substr(0, cut);
        }
        return t;
    };
    for (const TileSpec& sp : specs) {
        DiagramStep s;
        s.title = sp.title;
        s.caption = fit(sp.caption);
        s.legend = false;
        for (const auto& g : forms) s.objects.push_back(DiagramObject{g, sp.seeThrough ? "context" : "", {}, {}, 0});
        if (all.IsValid() && fbox.IsValid() && (all.m_max - all.m_min).Length() > (fbox.m_max - fbox.m_min).Length() * 1.02) {
            // Corners of the structure's box as points the engine fits but does not draw.
            ON_Polyline pl;
            pl.Append(all.m_min);
            pl.Append(all.m_max);
            s.objects.push_back(DiagramObject{std::make_shared<ON_PolylineCurve>(pl), "hidden_extent", {}, {}, 0});
        }
        dr.steps.push_back(std::move(s));
    }
    DiagramSheet sheet = buildDiagram(dr);
    sheet.style = &base;  // the engine kept its local copy's address; the caller's style outlives this
    // The extent line (an unknown role draws as a plain curve): take it out again.
    for (auto& t : sheet.tiles)
        t.items.erase(std::remove_if(t.items.begin(), t.items.end(), [](const DiagramItem& it) { return it.role == "hidden_extent"; }), t.items.end());
    // What hides: the form's triangles.
    std::vector<DiagramObject> objs;
    for (const auto& g : forms) objs.push_back(DiagramObject{g, "", {}, {}, 0});
    const auto tris = analysisTriangles(objs);
    std::function<bool(const ON_3dPoint&)> keep;
    ON_PlaneEquation keepEq;
    const bool section = view.kind == DiagramViewKind::Section;
    if (section) {
        ON_3dVector nrm = view.section.zaxis;
        nrm.Unitize();
        keepEq = ON_PlaneEquation(nrm.x, nrm.y, nrm.z, -(nrm * ON_3dVector(view.section.origin)));
        const double e = 1e-6 * size;
        keep = [keepEq, e](const ON_3dPoint& p) { return keepEq.ValueAt(p) <= e; };
    }
    const Result* read = readOf(in);
    const auto* sup = supportsOf(in);
    for (size_t ti = 0; ti < sheet.tiles.size() && ti < specs.size(); ++ti) {
        DiagramTile& tile = sheet.tiles[ti];
        const TileSpec& sp = specs[ti];
        Ctx c;
        c.sheet = &sheet;
        c.tile = &tile;
        c.size = size;
        c.info = info;
        c.keep = keep;
        c.seeThrough = sp.seeThrough;
        c.hider.right = sheet.viewRight, c.hider.up = sheet.viewUp, c.hider.fwd = sheet.viewForward;
        c.hider.keep = keep;
        c.hider.build(tris, size);
        // ---- tints
        if (sp.regions && read)
            for (const Region& r : read->regions) {
                const auto& t = ss.regions[int(r.kind)];
                tint(c, r.mesh, t.color, t.opacity, std::string("region:") + curvKey(r.kind));
            }
        if (sp.deviation && in.fun)
            for (const DeviationBand& b : in.fun->bands) {
                if (b.lo < 0.02 - 1e-9) continue;  // the lightest band is the white face itself
                tint(c, b.mesh, colorOf(b.color), ss.deviationOpacity, "deviation");
            }
        if (sp.skin)
            for (const auto& g : forms) {
                std::vector<DiagramObject> one{DiagramObject{g, "", {}, {}, 0}};
                ON_Mesh m;
                for (const auto& t3 : analysisTriangles(one)) {
                    const int k = m.m_V.Count();
                    m.SetVertex(k, t3[0]);
                    m.SetVertex(k + 1, t3[1]);
                    m.SetVertex(k + 2, t3[2]);
                    m.SetTriangle(m.m_F.Count(), k, k + 1, k + 2);
                }
                tint(c, m, ss.skin, ss.skinOpacity, "skin");
            }
        // ---- the form's sections, faint (a white curved roof reads as curved)
        if (view.kind != DiagramViewKind::Section) {
            DiagramLine fl = solid(base.color("ink2"), 0.35, sp.seeThrough ? 0.3 : 0.45);
            // The funicular's even net when there is one (a coarse render mesh of a flat saddle gives polygonal lines).
            std::vector<std::array<ON_3dPoint, 3>> even;
            if (in.fun)
                for (int i = 0; i < in.fun->design.m_F.Count(); ++i) {
                    const ON_MeshFace& f = in.fun->design.m_F[i];
                    even.push_back({ON_3dPoint(in.fun->design.Vertex(f.vi[0])), ON_3dPoint(in.fun->design.Vertex(f.vi[1])), ON_3dPoint(in.fun->design.Vertex(f.vi[2]))});
                }
            formLines(c, even.empty() ? tris : even, fl, 7);
        }
        // ---- the deviation's zones and marks (each value once, none on top of another)
        if (sp.zones && in.fun) {
            for (const DeviationZone& z : in.fun->zones)
                for (const ON_Polyline& pl : z.outline) {
                    std::vector<ON_3dPoint> pts(pl.Array(), pl.Array() + pl.Count());
                    drawRuns(c, pts, ss.zone, nullptr, "zone");
                }
            std::vector<std::pair<ON_2dPoint, std::string>> placed;
            for (const DeviationMark& m : in.fun->marks) {
                if (c.keep && !c.keep(m.at)) continue;
                if (c.hider.hidden(m.at)) continue;
                const std::string t = (m.sign > 0 ? "+" : "-") + pct(m.share);
                const ON_2dPoint p = c.at(m.at);
                bool clash = false;
                for (const auto& [q, s] : placed) clash = clash || s == t || len2(p, q) < 4 * ss.markSize;
                if (clash) continue;
                placed.push_back({p, t});
                DiagramItem tx = textAt(t, ss.markSize, 600, ss.zone.color, ON_2dPoint(p.x + 4, p.y - 3), "mark");
                const ON_BoundingBox bb = tx.box();
                c.over.push_back(fillItem({{ON_2dPoint(bb.m_min.x - 1.5, bb.m_min.y - 1), ON_2dPoint(bb.m_max.x + 1.5, bb.m_min.y - 1),
                                            ON_2dPoint(bb.m_max.x + 1.5, bb.m_max.y + 1), ON_2dPoint(bb.m_min.x - 1.5, bb.m_max.y + 1)}},
                                          base.color("paper"), 0.85, "mark", "halo"));
                c.over.push_back(fillItem({{ON_2dPoint(p.x - 1.6, p.y - 1.6), ON_2dPoint(p.x + 1.6, p.y - 1.6), ON_2dPoint(p.x + 1.6, p.y + 1.6),
                                            ON_2dPoint(p.x - 1.6, p.y + 1.6)}},
                                          ss.zone.color, 1, "mark", "mark"));
                c.over.push_back(std::move(tx));
                if (info) ++info->marks;
            }
        }
        // ---- force flow
        if (sp.flow && !section)
            for (const ForceLine& fl : in.flow) {
                DiagramLine l = solid(fl.tension ? ss.tension : ss.compression, ss.flowWidth, ss.flowOpacity);
                drawRuns(c, fl.points, l, nullptr, fl.tension ? "tension" : "compression");
                if (info) ++info->flowLines, info->tensionLines += fl.tension ? 1 : 0;
                // An arrowhead where a compression line reaches its support (the last point in sight).
                if (!fl.tension && fl.reachesSupport && fl.points.size() >= 3) {
                    const ON_3dPoint e = fl.points.back();
                    if ((c.keep && !c.keep(e)) || c.hider.hidden(e)) continue;
                    ON_3dPoint before = fl.points[fl.points.size() - 2];
                    for (size_t k = fl.points.size() - 2; k-- > 0;) {
                        before = fl.points[k];
                        if (len2(c.at(before), c.at(e)) > 2 * ss.flowArrow) break;
                    }
                    const ON_2dPoint tip = c.at(e), from = c.at(before);
                    ON_2dVector d = tip - from;
                    if (!d.Unitize()) continue;
                    const ON_2dVector nn(-d.y, d.x);
                    const double a = ss.flowArrow;
                    c.over.push_back(fillItem({{tip, tip - d * a + nn * (a * 0.45), tip - d * a - nn * (a * 0.45)}}, l.color, ss.flowOpacity, "structure",
                                              "compression_arrow"));
                }
            }
        // ---- members
        const double gridPx = in.lay ? in.lay->spacing * sheet.scale : 0;
        if (in.lay) {
            for (int pass = 0; pass < 2; ++pass)  // secondary first, primary over it
                for (const Member& m : in.lay->members) {
                    const bool prim = isPrimaryRole(m.role);
                    if ((pass == 0) == prim) continue;
                    const Show show = prim ? sp.primary : sp.secondary;
                    if (show == Show::None) continue;
                    DiagramLine l = memberLine(ss, m.role);
                    // A dense grid in a small tile drawn at its own weight is a black mass: the weight follows the grid
                    // spacing on the sheet (about a tenth of it), never above the style's.
                    if (gridPx > 0 && (m.role == Role::Primary || m.role == Role::Secondary || m.role == Role::Bracket))
                        l.width = std::clamp(l.width * std::min(1.0, 0.085 * gridPx / ss.primary.width), 0.35, l.width);
                    if (sp.thin) l.width = std::min(l.width, 0.5), l.opacity = std::min(l.opacity, 0.7);
                    // A section: what lies beyond the cut is a fine grey line; the cut, its dots and the compression
                    // line lead.
                    if (section) l = ss.behind, l.width = 0.55, l.opacity = 0.6;
                    if (show == Show::Step) l.color = ss.stepColor, l.opacity = std::max(l.opacity, 0.9);
                    std::vector<ON_3dPoint> pts(m.line.Array(), m.line.Array() + m.line.Count());
                    drawRuns(c, pts, l, &ss.behind, show == Show::Step ? "operated" : std::string("member:") + roleKey(m.role));
                    if (info) prim ? ++info->primary : ++info->secondary;
                }
            // Shells (a shell is its own primary structure): a tint like the skin.
            if (sp.primary != Show::None && !in.lay->shells.empty() && !sp.skin) {
                for (const auto& g : forms) {
                    std::vector<DiagramObject> one{DiagramObject{g, "", {}, {}, 0}};
                    ON_Mesh m;
                    for (const auto& t3 : analysisTriangles(one)) {
                        const int k = m.m_V.Count();
                        m.SetVertex(k, t3[0]);
                        m.SetVertex(k + 1, t3[1]);
                        m.SetVertex(k + 2, t3[2]);
                        m.SetTriangle(m.m_F.Count(), k, k + 1, k + 2);
                    }
                    tint(c, m, sp.primary == Show::Step ? ss.stepColor : base.color("ink2"), sp.primary == Show::Step ? 0.35 : 0.18, "shell");
                }
            }
            // The section: members it cuts, as dots.
            if (section)
                for (const Member& m : in.lay->members) {
                    if (sp.primary == Show::None && isPrimaryRole(m.role)) continue;
                    for (int k = 1; k < m.line.Count(); ++k) {
                        const double a = keepEq.ValueAt(m.line[k - 1]), b = keepEq.ValueAt(m.line[k]);
                        if ((a <= 0) == (b <= 0) || std::fabs(a - b) < 1e-15) continue;
                        const ON_3dPoint x = m.line[k - 1] + (m.line[k] - m.line[k - 1]) * (a / (a - b));
                        const ON_2dPoint p = c.at(x);
                        const double r = isPrimaryRole(m.role) ? ss.cutDot : ss.cutDot * 0.6;
                        const DiagramColor col = (isPrimaryRole(m.role) ? sp.primary : sp.secondary) == Show::Step ? ss.stepColor : base.color("ink");
                        DiagramItem dot;
                        dot.kind = DiagramItem::Kind::Circle;
                        dot.layer = "structure";
                        dot.role = "cut";
                        dot.center = p;
                        dot.radius = r;
                        dot.fill = true;
                        dot.fillColor = col;
                        c.over.push_back(dot);
                    }
                }
        }
        // ---- the section's own lines: the form's cut heavy, the compression-only line beside it
        if (section) {
            auto cutOf = [&](const std::vector<std::array<ON_3dPoint, 3>>& ts, const DiagramLine& l, const std::string& role) {
                for (const auto& t : ts) {
                    std::vector<ON_3dPoint> xs;
                    for (int k = 0; k < 3; ++k) {
                        const ON_3dPoint &a = t[size_t(k)], &b = t[size_t((k + 1) % 3)];
                        const double va = keepEq.ValueAt(a), vb = keepEq.ValueAt(b);
                        if ((va <= 0) != (vb <= 0) && std::fabs(va - vb) > 1e-15) xs.push_back(a + (b - a) * (va / (va - vb)));
                    }
                    if (xs.size() == 2) c.over.push_back(lineItem({c.at(xs[0]), c.at(xs[1])}, l, "section", role));
                }
            };
            cutOf(tris, ss.cut, "form_cut");
            if (sp.flow && in.fun && !in.fun->tension) {
                std::vector<std::array<ON_3dPoint, 3>> ft;
                for (int i = 0; i < in.fun->found.m_F.Count(); ++i) {
                    const ON_MeshFace& f = in.fun->found.m_F[i];
                    ft.push_back({ON_3dPoint(in.fun->found.Vertex(f.vi[0])), ON_3dPoint(in.fun->found.Vertex(f.vi[1])), ON_3dPoint(in.fun->found.Vertex(f.vi[2]))});
                }
                cutOf(ft, ss.foundCut, "found_cut");
            }
        }
        // ---- supports
        if (sp.supports != Show::None && sup) {
            const DiagramColor col = sp.supports == Show::Step ? ss.stepColor : base.color("ink");
            DiagramLine ln = ss.supportLine;
            ln.color = col;
            for (const SupportGroup& g : *sup) {
                std::vector<ON_2dPoint> tips;
                if (g.line) {
                    for (const ON_Line& l : g.lines) {
                        drawRuns(c, {l.from, l.to}, ln, &ss.behind, sp.supports == Show::Step ? "operated" : "support");
                        const double L = len2(c.at(l.from), c.at(l.to));
                        const int n = std::max(1, int(L / ss.triangleSpacing));
                        for (int k = 0; k <= n; ++k) {
                            if (k == 0 && !tips.empty()) continue;
                            const ON_3dPoint q = l.from + (l.to - l.from) * (double(k) / n);
                            const ON_2dPoint p = c.at(q);
                            bool apart = true;
                            for (const auto& o : tips) apart = apart && len2(o, p) > 0.6 * ss.triangleSpacing;
                            if (!apart) continue;
                            if ((c.keep && !c.keep(q))) continue;
                            tips.push_back(p);
                            const bool hid = !c.seeThrough && c.hider.hidden(q);
                            if (hid && !c.seeThrough) continue;  // the far side's supports: the heavy line along it is enough
                            c.over.push_back(triangleAt(p, ss.triangle * 0.8, col, 1, sp.supports == Show::Step ? "operated" : "support"));
                        }
                    }
                } else {
                    for (const ON_3dPoint& q : g.points) {
                        if (c.keep && !c.keep(q)) continue;
                        const bool hid = !c.seeThrough && c.hider.hidden(q);
                        c.over.push_back(triangleAt(c.at(q), ss.triangle, col, hid ? 0.3 : 1, sp.supports == Show::Step ? "operated" : "support"));
                    }
                }
                if (info) ++info->supports;
            }
        }
        // ---- the legend row (under the caption)
        {
            double x = tile.x + base.caption.x;
            const double y = tile.y + tile.h - 9;
            for (size_t k = 0; k < sp.legend.size(); ++k) {
                const auto& [label, color] = sp.legend[k];
                const int kind = k < sp.legendKind.size() ? sp.legendKind[k].second : 0;
                const double sw = ss.legendSwatch;
                if (kind == 0) c.over.push_back(lineItem({ON_2dPoint(x, y - 3), ON_2dPoint(x + sw, y - 3)}, solid(color, 1.6), "legend", "legend"));
                else if (kind == 1)
                    c.over.push_back(fillItem({{ON_2dPoint(x, y - 7), ON_2dPoint(x + sw, y - 7), ON_2dPoint(x + sw, y), ON_2dPoint(x, y)}}, color, 0.9, "legend", "legend"));
                else c.over.push_back(triangleAt(ON_2dPoint(x + sw / 2, y - 7), 7, color, 1, "legend"));
                DiagramItem t = textAt(label, ss.legendSize, 400, base.color("ink2"), ON_2dPoint(x + sw + 4, y), "legend");
                const double w = t.box().IsValid() ? t.box().m_max.x - t.box().m_min.x : 6.0 * double(label.size());
                c.over.push_back(std::move(t));
                x += sw + 4 + w + 12;
            }
        }
        // Tints and faint members go after the faces (before the outlines would be better, but the outlines are thin and
        // dark enough to read through a pale tint); then the lines and marks.
        auto firstBand = std::find_if(tile.items.begin(), tile.items.end(), [](const DiagramItem& it) {
            return it.layer == "text" || it.layer == "band" || it.layer == "legend";
        });
        const size_t at = size_t(firstBand - tile.items.begin());
        std::vector<DiagramItem> outlines, rest;
        // Outlines of the form (the engine's "line" layer) drawn again over the tints so the mass keeps its edges.
        for (size_t i = 0; i < at; ++i)
            if (tile.items[i].layer == "line" && tile.items[i].kind == DiagramItem::Kind::Polyline) outlines.push_back(tile.items[i]);
        std::vector<DiagramItem> merged(tile.items.begin(), tile.items.begin() + std::ptrdiff_t(at));
        merged.insert(merged.end(), c.under.begin(), c.under.end());
        merged.insert(merged.end(), outlines.begin(), outlines.end());
        merged.insert(merged.end(), c.over.begin(), c.over.end());
        merged.insert(merged.end(), tile.items.begin() + std::ptrdiff_t(at), tile.items.end());
        tile.items = std::move(merged);
        (void)zh;
    }
    return sheet;
}

void shiftSheet(DiagramSheet& s, double dx, double dy)
{
    for (auto& t : s.tiles) {
        t.x += dx, t.y += dy;
        t.drawingBottom += dy;
        t.viewTo.x += dx, t.viewTo.y += dy;
        for (auto& it : t.items) {
            it.center.x += dx, it.center.y += dy;
            for (auto& r : it.rings)
                for (auto& p : r) p.x += dx, p.y += dy;
        }
    }
}

std::string meters(double m) { return m >= 100 ? fmt("%.0f m", m) : fmt(m >= 10 ? "%.0f m" : "%.1f m", m); }

std::string shortName(const System* s, bool zh)
{
    if (!s) return {};
    std::string n = zh ? s->nameZh : s->name;
    if (const size_t p = n.find(" ("); p != std::string::npos) n = n.substr(0, p);
    if (const size_t p = n.find("（"); p != std::string::npos) n = n.substr(0, p);
    return n;
}

}  // namespace

DiagramSheet structureDiagram(const StructureDiagramRequest& rq, StructureDiagramInfo* info)
{
    const DiagramStyle& base = rq.style ? *rq.style : diagramStyle();
    const StructureDrawStyle& ss = structureDrawStyle(base);
    StructureDiagramInfo local;
    if (!info) info = &local;
    Inputs in;
    in.read = rq.read;
    in.fun = rq.funicular && rq.funicular->ok ? rq.funicular : nullptr;
    in.lay = rq.layout && rq.layout->ok ? rq.layout : nullptr;
    const ON_BoundingBox fbox = boxOf(rq.forms);
    const double plan = fbox.IsValid() ? std::max(fbox.m_max.x - fbox.m_min.x, fbox.m_max.y - fbox.m_min.y) : 1;
    if (in.fun) in.flow = forceLines(*in.fun, ss.flowSpacing * plan);
    const Result* read = readOf(in);
    const double mpu = rq.metersPerUnit > 0 ? rq.metersPerUnit : 1;
    const bool zh = rq.zh;
    const bool inside = in.lay && membersInside(in.lay->grid);
    const DiagramColor ink = base.color("ink");
    DiagramView axon;
    axon.kind = DiagramViewKind::Axon;
    axon.from = rq.from;

    auto legendFlow = [&](TileSpec& t) {
        if (in.flow.empty()) return;
        const bool anyC = std::any_of(in.flow.begin(), in.flow.end(), [](const ForceLine& f) { return !f.tension; });
        const bool anyT = std::any_of(in.flow.begin(), in.flow.end(), [](const ForceLine& f) { return f.tension; });
        if (anyC) t.legend.push_back({zh ? "受压" : "compression", ss.compression}), t.legendKind.push_back({"line", 0});
        if (anyT) t.legend.push_back({zh ? "受拉" : "tension", ss.tension}), t.legendKind.push_back({"line", 0});
    };

    std::vector<std::string> sysLine;
    const std::string sysName = in.lay ? shortName(in.lay->system, zh) : std::string();

    if (rq.kind == "steps") {
        std::vector<TileSpec> specs(6);
        auto title = [&](const char* key) {
            for (const auto& s : ss.steps)
                if (s.key == key) return s.title;
            return std::string(key);
        };
        // 1 form: the curvature regions.
        specs[0].title = title("form");
        specs[0].regions = true;
        specs[0].supports = Show::None, specs[0].primary = Show::None, specs[0].secondary = Show::None;
        if (read) {
            const Features& f = read->f;
            std::vector<std::pair<double, int>> order;
            for (int k = 0; k < kCurvKinds; ++k) order.push_back({f.share[k], k});
            std::sort(order.rbegin(), order.rend());
            std::string cap;
            for (const auto& [sh, k] : order) {
                if (sh < 0.05) continue;
                const auto& t = ss.regions[k];
                specs[0].legend.push_back({(zh ? t.labelZh : t.label) + " " + fmt("%.0f%%", sh * 100), t.color});
                specs[0].legendKind.push_back({"fill", 1});
            }
            const double span = f.span * mpu, rise = f.rise * mpu;
            cap = zh ? "跨度 " + meters(span) + "，矢高 " + meters(rise) + "，矢跨比 " + ratioText(f.riseSpan)
                     : "Span " + meters(span) + ", rise " + meters(rise) + ", rise/span " + ratioText(f.riseSpan);
            if (f.cantilever > 0 && f.cantileverRatio > 0.15) cap += zh ? "，悬挑 " + meters(f.cantilever * mpu) : ", cantilever " + meters(f.cantilever * mpu);
            specs[0].caption = cap;
        }
        // 2 supports.
        specs[1].title = title("supports");
        specs[1].supports = Show::Step, specs[1].primary = Show::None, specs[1].secondary = Show::None;
        if (read) {
            const Features& f = read->f;
            int lines = 0, points = 0;
            for (const SupportGroup& g : read->supports) g.line ? ++lines : ++points;
            std::string cap;
            if (f.support == Support::Edge || (lines && !points))
                cap = zh ? "沿边落地，支座线共 " + meters(f.supportLength * mpu) : "Lands along its edges: " + meters(f.supportLength * mpu) + " of support";
            else if (points)
                cap = zh ? std::to_string(points + lines) + " 处落地，最远相隔 " + meters(f.supportSpacing * mpu)
                         : "On " + std::to_string(points + lines) + " supports, up to " + meters(f.supportSpacing * mpu) + " apart";
            else cap = zh ? "几乎不落地：请给支座" : "Barely touches the ground: give the supports";
            specs[1].caption = cap;
            specs[1].legend.push_back({zh ? "支座（本步）" : "support (this step)", ss.stepColor});
            specs[1].legendKind.push_back({"tri", 2});
        }
        // 3 force flow and deviation.
        specs[2].title = title("flow");
        specs[2].flow = true, specs[2].deviation = true, specs[2].zones = true;
        specs[2].primary = Show::None, specs[2].secondary = Show::None;
        if (in.fun) {
            const char* lvl[3][2] = {{"small", "小"}, {"medium", "中等"}, {"large", "大"}};
            const int L = int(in.fun->level);
            specs[2].caption = zh ? std::string("离只受压的形状：") + lvl[L][1] + "（九成 " + pct(in.fun->p90Share) + "）"
                                  : std::string("Off the compression shape: ") + lvl[L][0] + " (p90 " + pct(in.fun->p90Share) + ")";
            if (in.fun->tension) specs[2].caption = zh ? "马鞍形：拱向受压，悬挂向受拉" : "Saddle: arching way in compression, hanging way in tension";
            legendFlow(specs[2]);
            if (!in.fun->bands.empty() && in.fun->bands.back().area > 0) {
                const ON_Color dc = deviationBandColor(3);
                specs[2].legend.push_back({zh ? "偏差" : "deviation", colorOf(dc)});
                specs[2].legendKind.push_back({"fill", 1});
            }
        } else {
            specs[2].caption = zh ? "没有找形（StructureFunicular）" : "No funicular run (StructureFunicular)";
        }
        // 4 primary, 5 secondary, 6 skin.
        specs[3].title = title("primary");
        specs[3].primary = Show::Step, specs[3].secondary = Show::None;
        specs[3].seeThrough = inside;
        specs[4].title = title("secondary");
        specs[4].secondary = Show::Step;
        specs[4].seeThrough = inside;
        specs[5].title = title("skin");
        specs[5].skin = true;
        specs[5].thin = true;
        if (in.lay) {
            const LayoutResult& r = *in.lay;
            std::string zone;
            if (rq.quick)
                if (const QuickSize* z = rq.quick->zone()) zone = depthText(z->mm);
            const std::string grid = zh ? gridNameZh(r.grid) : gridName(r.grid);
            // What to leave first (the number the architect needs), then the system, then the grid: a long caption
            // loses its tail.
            specs[3].caption = (zone.empty() ? std::string() : (zh ? "留约 " : "Leave about ") + zone + (zh ? "；" : "; ")) + sysName +
                               (r.grid == Grid::Shell ? std::string() : (zh ? "，" : ", ") + grid);
            const double secM = (r.roleLength[int(Role::Secondary)] + r.roleLength[int(Role::Bracket)]) * mpu;
            const int secN = r.roleCount[int(Role::Secondary)] + r.roleCount[int(Role::Bracket)];
            specs[4].caption = secN ? (zh ? "次结构 " + std::to_string(secN) + " 根，共 " + meters(secM) : std::to_string(secN) + " secondary members, " + meters(secM))
                                    : (zh ? "没有次结构：一层网格就是全部" : "None: one layer of grid does it all");
            if (!r.shells.empty()) {
                specs[5].caption = zh ? "壳本身就是表皮：厚 " + depthText(r.shellThickness * mpu * 1000) : "The shell is the skin: " + depthText(r.shellThickness * mpu * 1000) + " thick";
            } else if (r.panels > 0) {
                specs[5].caption = zh ? std::to_string(r.panels) + " 块嵌板，" + std::to_string(r.nonPlanar) + " 块不平"
                                      : std::to_string(r.panels) + " panels, " + std::to_string(r.nonPlanar) + " not flat";
                if (rq.quick && rq.quick->panels.applies)
                    specs[5].caption += zh ? "（超出冷弯 " + std::to_string(rq.quick->panels.beyond) + "）" : " (" + std::to_string(rq.quick->panels.beyond) + " past cold-bent)";
            } else {
                specs[5].caption = zh ? "表皮挂在结构上" : "The skin hung on the structure";
            }
            specs[3].legend.push_back({zh ? "主结构（本步）" : "primary (this step)", ss.stepColor});
            specs[3].legendKind.push_back({"line", 0});
            specs[4].legend.push_back({zh ? "次结构（本步）" : "secondary (this step)", ss.stepColor});
            specs[4].legendKind.push_back({"line", 0});
            specs[4].legend.push_back({zh ? "主结构" : "primary", ink});
            specs[4].legendKind.push_back({"line", 0});
        } else {
            for (int k = 3; k < 6; ++k) specs[size_t(k)].caption = zh ? "还没有布置结构（StructureLayout）" : "No structure laid out yet (StructureLayout)";
        }
        DiagramSheet sheet = drawSheet(rq.forms, in, specs, axon, base, ss, mpu, zh, 3, 1.0, info);
        // 52D's card beside the steps.
        if (rq.card && rq.quick) {
            QuickCardOptions qo;
            qo.zh = zh;
            qo.width = 300;
            arch::schedule::CardLayout cl = card(*rq.quick, base, qo);
            DiagramTile t = std::move(cl.tile);
            const double x0 = sheet.width + 16, y0 = 0;
            for (DiagramItem& it : t.items) {
                it.center.x += x0, it.center.y += y0;
                for (auto& ring : it.rings)
                    for (ON_2dPoint& p : ring) p.x += x0, p.y += y0;
            }
            t.x = x0, t.y = y0, t.w = qo.width, t.h = cl.height;
            t.drawingBottom = cl.height;
            t.index = int(sheet.tiles.size());
            sheet.width = x0 + qo.width + 16;
            sheet.height = std::max(sheet.height, cl.height);
            sheet.tiles.push_back(std::move(t));
        }
        if (inside) info->notes.push_back(zh ? "主次结构在形体里面：那两格的形体画成透明的" : "the members stand inside the form: in those two tiles the form is drawn see-through");
        return sheet;
    }

    // ---- one view, or the three side by side
    auto single = [&](DiagramViewKind kind, const LayoutResult* layOne, const Quick* qOne, double scale) {
        Inputs one = in;
        one.lay = layOne && layOne->ok ? layOne : nullptr;
        const std::string sysOne = one.lay ? shortName(one.lay->system, zh) : std::string();
        const bool insideOne = one.lay && membersInside(one.lay->grid);
        TileSpec sp;
        DiagramView v;
        v.kind = kind;
        v.from = rq.from;
        const char* names[3][2] = {{"AXON  轴测", ""}, {"SECTION  剖面", ""}, {"PLAN  平面", ""}};
        sp.title = names[kind == DiagramViewKind::Axon ? 0 : kind == DiagramViewKind::Section ? 1 : 2][0];
        // The force flow in a single view only where the form follows it (small or medium): on a form that bends the
        // lines say little and crowd the members (the step diagram's own tile still shows them, with the deviation).
        sp.flow = rq.flow && in.fun && (in.fun->tension || in.fun->level != DeviationLevel::Large);
        sp.seeThrough = insideOne;
        if (kind == DiagramViewKind::Section && fbox.IsValid()) {
            const ON_3dPoint cen = fbox.Center();
            const bool alongX = (fbox.m_max.x - fbox.m_min.x) >= (fbox.m_max.y - fbox.m_min.y);
            v.section = ON_Plane(cen, alongX ? -ON_3dVector::YAxis : ON_3dVector::XAxis);
        }
        std::string cap = sysOne;
        if (one.lay && qOne)
            if (const QuickSize* z = qOne->zone()) cap += std::string(cap.empty() ? "" : (zh ? "，" : ", ")) + (zh ? "留约 " : "leave about ") + depthText(z->mm);
        if (in.fun && kind == DiagramViewKind::Section && !in.fun->tension) cap += std::string(cap.empty() ? "" : (zh ? "；" : "; ")) + (zh ? "蓝线为只受压的形状" : "blue: the compression-only line");
        if (cap.empty() && read) cap = (zh ? "跨度 " : "Span ") + meters(read->f.span * mpu);
        sp.caption = cap;
        if (one.lay) {
            sp.legend.push_back({zh ? "主结构" : "primary", ink});
            sp.legendKind.push_back({"line", 0});
            if (one.lay->roleCount[int(Role::Secondary)] + one.lay->roleCount[int(Role::Bracket)]) {
                sp.legend.push_back({zh ? "次结构" : "secondary", base.color("ink2")});
                sp.legendKind.push_back({"line", 0});
            }
        }
        sp.legend.push_back({zh ? "支座" : "support", ink});
        sp.legendKind.push_back({"tri", 2});
        if (sp.flow) legendFlow(sp);
        return drawSheet(rq.forms, one, {sp}, v, base, ss, mpu, zh, 1, scale, info);
    };
    if (rq.kind == "axon") return single(DiagramViewKind::Axon, in.lay, rq.quick, 1.45);
    if (rq.kind == "section") return single(DiagramViewKind::Section, in.lay, rq.quick, 1.45);
    if (rq.kind == "plan") return single(DiagramViewKind::Plan, in.lay, rq.quick, 1.45);
    DiagramSheet out;
    out.style = &base;
    double x = 0;
    // compare: each system's axonometric in a row, its quick-number card under it
    if (rq.kind == "compare") {
        const double gap = 14;
        double bottom = 0;
        std::vector<std::pair<double, double>> cols;  // x, width of each column
        for (size_t i = 0; i < rq.layouts.size(); ++i) {
            const LayoutResult* L = rq.layouts[i];
            if (!L || !L->ok) continue;
            DiagramSheet s = single(DiagramViewKind::Axon, L, i < rq.quicks.size() ? rq.quicks[i] : nullptr, 1.0);
            // The title says which option (the system's name is the caption's first words); the number counts the options.
            char num[8];
            std::snprintf(num, sizeof num, "%02d", int(cols.size() + 1));
            if (!s.tiles.empty()) s.tiles.front().title = std::string(zh ? "方案  " : "OPTION  ") + std::to_string(cols.size() + 1), s.tiles.front().number = num;
            for (auto& t : s.tiles)
                for (auto& it : t.items) {
                    if (it.kind != DiagramItem::Kind::Text) continue;
                    if (it.text.rfind("AXON", 0) == 0) it.text = zh ? "方案 " + std::to_string(cols.size() + 1) : "OPTION " + std::to_string(cols.size() + 1);
                    else if (it.text == "01") it.text = num;
                }
            shiftSheet(s, x, 0);
            cols.push_back({x, s.width});
            if (out.tiles.empty()) {
                out.scale = s.scale;
                out.viewRight = s.viewRight, out.viewUp = s.viewUp, out.viewForward = s.viewForward, out.viewFrom = s.viewFrom;
            }
            for (auto& t : s.tiles) {
                t.index = int(out.tiles.size());
                out.tiles.push_back(std::move(t));
            }
            bottom = std::max(bottom, s.height);
            x += s.width;
        }
        double cardBottom = bottom;
        for (size_t i = 0, c = 0; i < rq.layouts.size() && c < cols.size(); ++i) {
            const LayoutResult* L = rq.layouts[i];
            if (!L || !L->ok) continue;
            const Quick* q = i < rq.quicks.size() ? rq.quicks[i] : nullptr;
            const auto [cx, cw] = cols[c++];
            if (!q) continue;
            QuickCardOptions qo;
            qo.zh = zh;
            qo.width = std::min(300.0, cw - 2 * gap);
            arch::schedule::CardLayout cl = card(*q, base, qo);
            DiagramTile t = std::move(cl.tile);
            const double x0 = cx + (cw - qo.width) / 2, y0 = bottom + gap;
            for (DiagramItem& it : t.items) {
                it.center.x += x0, it.center.y += y0;
                for (auto& ring : it.rings)
                    for (ON_2dPoint& p : ring) p.x += x0, p.y += y0;
            }
            t.x = x0, t.y = y0, t.w = qo.width, t.h = cl.height;
            t.drawingBottom = y0 + cl.height;
            t.index = int(out.tiles.size());
            cardBottom = std::max(cardBottom, y0 + cl.height + gap);
            out.tiles.push_back(std::move(t));
        }
        out.width = x;
        out.height = cardBottom;
        return out;
    }
    // views
    for (DiagramViewKind k : {DiagramViewKind::Axon, DiagramViewKind::Section, DiagramViewKind::Plan}) {
        DiagramSheet s = single(k, in.lay, rq.quick, 1.45);
        shiftSheet(s, x, 0);
        if (out.tiles.empty()) {
            out.scale = s.scale;
            out.viewRight = s.viewRight, out.viewUp = s.viewUp, out.viewForward = s.viewForward, out.viewFrom = s.viewFrom;
        }
        for (auto& t : s.tiles) {
            t.index = int(out.tiles.size());
            out.tiles.push_back(std::move(t));
        }
        for (auto& n : s.notes) out.notes.push_back(n);
        x += s.width;
        out.height = std::max(out.height, s.height);
    }
    out.width = x;
    return out;
}

std::vector<std::string> checkStructureDiagram(const DiagramSheet& sheet)
{
    std::vector<std::string> problems;
    const DiagramStyle& st = sheet.style ? *sheet.style : diagramStyle();
    const DiagramColor ink = st.color("ink"), op = st.color("op");
    std::map<int, std::set<std::string>> marks;
    for (const DiagramTile& t : sheet.tiles)
        for (const DiagramItem& it : t.items) {
            if (it.kind == DiagramItem::Kind::Polyline && !it.dash.empty() && it.strokeColor == ink) {
                problems.push_back("tile " + std::to_string(t.index + 1) + ": a black dashed line (" + it.layer + "/" + it.role +
                                   "): black dashes are the step before in the grammar");
                break;
            }
            if (it.layer == "structure" && it.kind == DiagramItem::Kind::Polyline && it.strokeColor == op && it.role != "operated")
                problems.push_back("tile " + std::to_string(t.index + 1) + ": red on a member that is not this step's");
            if (it.layer == "mark" && it.kind == DiagramItem::Kind::Text && !marks[t.index].insert(it.text).second)
                problems.push_back("tile " + std::to_string(t.index + 1) + ": the value " + it.text + " marked twice");
        }
    return problems;
}

}  // namespace dn::structure

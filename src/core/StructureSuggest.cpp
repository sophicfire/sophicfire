// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52A (docs/commands/structure.md): reading a form for a structure, and the candidate systems (rule data in
// data/struct_systems/, built in). Our own reading of public, textbook ideas; concept only.
#include "core/StructureSuggest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <set>
#include <unordered_map>

#include "core/Meshing.h"
#include "core/ModelCheck.h"
#include "core/SubD.h"

namespace dn::structure {

namespace {

struct BuiltInText {
    const char* name;
    const char* text;
};
const BuiltInText kSystemTexts[] = {
#include "core/StructSystemsData.inc"
};

const double kNaN = std::numeric_limits<double>::quiet_NaN();

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

// Metres to one decimal ("14.0 m"); millimetres below a metre for sizes.
std::string metres(double m) { return fmt(std::fabs(m) < 10 ? "%.1f m" : "%.0f m", m); }
std::string sizeText(double m)
{
    if (m < 1) return fmt("%.0f mm", std::round(m * 100) * 10);  // to 10 mm: a rule of thumb, not a calculation
    return fmt("%.1f m", m);
}
std::string percent(double share) { return fmt("%.0f%%", share * 100); }

std::string replaceAll(std::string s, const std::string& from, const std::string& to)
{
    for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
    return s;
}

// ------------------------------------------------------------------ schema check

const char* kindName(json::Value::Kind k)
{
    switch (k) {
    case json::Value::Kind::Null: return "null";
    case json::Value::Kind::Bool: return "boolean";
    case json::Value::Kind::Number: return "number";
    case json::Value::Kind::String: return "string";
    case json::Value::Kind::Array: return "array";
    case json::Value::Kind::Object: return "object";
    }
    return "?";
}

bool typeMatches(const std::string& t, const json::Value& v)
{
    if (t == "number") return v.isNumber();
    if (t == "integer") return v.isNumber() && v.n == std::floor(v.n);
    if (t == "string") return v.isString();
    if (t == "boolean") return v.isBool();
    if (t == "object") return v.isObject();
    if (t == "array") return v.isArray();
    if (t == "null") return v.isNull();
    return true;
}

void check(const json::Value& root, const json::Value& s, const json::Value& v, const std::string& path, std::vector<std::string>& out)
{
    const std::string at = path.empty() ? std::string("(top)") : path;
    if (const json::Value* ref = s.get("$ref"); ref && ref->isString()) {
        const std::string prefix = "#/$defs/";
        const json::Value* defs = root.get("$defs");
        const json::Value* target = (defs && ref->s.rfind(prefix, 0) == 0) ? defs->get(ref->s.substr(prefix.size())) : nullptr;
        if (!target) {
            out.push_back(at + ": the schema's $ref " + ref->s + " names nothing");
            return;
        }
        check(root, *target, v, path, out);
        return;
    }
    if (const json::Value* t = s.get("type")) {
        bool ok = false;
        std::string want;
        if (t->isString()) ok = typeMatches(t->s, v), want = t->s;
        else if (t->isArray())
            for (const auto& i : t->items)
                if (i.isString()) {
                    ok = ok || typeMatches(i.s, v);
                    want += (want.empty() ? "" : " or ") + i.s;
                }
        if (!ok) {
            out.push_back(at + ": expected " + want + ", got " + kindName(v.kind));
            return;
        }
    }
    if (const json::Value* e = s.get("enum"); e && e->isArray()) {
        bool found = false;
        std::string list;
        for (const auto& i : e->items) {
            if ((i.isString() && v.isString() && i.s == v.s) || (i.isNumber() && v.isNumber() && i.n == v.n)) found = true;
            list += (list.empty() ? "" : ", ") + (i.isString() ? i.s : fmt("%g", i.n));
        }
        if (!found) out.push_back(at + ": \"" + (v.isString() ? v.s : json::write(v)) + "\" is not one of " + list);
    }
    if (v.isNumber()) {
        if (const json::Value* m = s.get("minimum"); m && m->isNumber() && v.n < m->n)
            out.push_back(at + ": " + fmt("%g", v.n) + " is below the least allowed, " + fmt("%g", m->n));
        if (const json::Value* m = s.get("maximum"); m && m->isNumber() && v.n > m->n)
            out.push_back(at + ": " + fmt("%g", v.n) + " is above the most allowed, " + fmt("%g", m->n));
    }
    if (v.isString())
        if (const json::Value* m = s.get("minLength"); m && m->isNumber() && double(v.s.size()) < m->n) out.push_back(at + ": empty");
    if (v.isArray()) {
        if (const json::Value* m = s.get("minItems"); m && m->isNumber() && double(v.items.size()) < m->n)
            out.push_back(at + ": needs at least " + fmt("%g", m->n) + " item(s), has " + std::to_string(v.items.size()));
        if (const json::Value* m = s.get("maxItems"); m && m->isNumber() && double(v.items.size()) > m->n)
            out.push_back(at + ": takes at most " + fmt("%g", m->n) + " item(s), has " + std::to_string(v.items.size()));
        if (const json::Value* it = s.get("items"); it && it->isObject())
            for (size_t i = 0; i < v.items.size(); ++i) check(root, *it, v.items[i], path + "[" + std::to_string(i) + "]", out);
    }
    if (v.isObject()) {
        const json::Value* props = s.get("properties");
        if (const json::Value* req = s.get("required"); req && req->isArray())
            for (const auto& r : req->items)
                if (r.isString() && !v.get(r.s)) out.push_back((path.empty() ? "" : path + ".") + r.s + ": missing (required)");
        const json::Value* extra = s.get("additionalProperties");
        for (const auto& [k, x] : v.fields) {
            const std::string kp = (path.empty() ? "" : path + ".") + k;
            if (!k.empty() && k[0] == '_') continue;
            const json::Value* ps = props ? props->get(k) : nullptr;
            if (ps) {
                check(root, *ps, x, kp, out);
            } else if (extra && extra->isBool() && !extra->b) {
                std::string known;
                if (props)
                    for (const auto& [pk, unused] : props->fields) known += (known.empty() ? "" : ", ") + pk;
                out.push_back(kp + ": not a known field (known: " + known + ")");
            } else if (extra && extra->isObject()) {
                check(root, *extra, x, kp, out);
            }
        }
    }
}

// ------------------------------------------------------------------ the rule data

void readRange(const json::Value* v, Range& r)
{
    if (!v || !v->isObject()) return;
    r.set = true;
    r.min = v->num("min", 0);
    r.max = v->num("max", 1e9);
    const json::Value* b = v->get("best");
    if (b && b->isArray() && b->items.size() == 2) r.bestLo = b->items[0].n, r.bestHi = b->items[1].n;
    else r.bestLo = r.min, r.bestHi = r.max;
}

System readSystem(const json::Value& v, const std::string& file)
{
    System s;
    s.file = file;
    s.id = v.str("id");
    s.name = v.str("name");
    s.nameZh = v.str("name_zh", s.name);
    s.family = v.str("family");
    s.summary = v.str("summary");
    s.summaryZh = v.str("summary_zh", s.summary);
    s.why = v.str("why");
    s.whyZh = v.str("why_zh", s.why);
    s.always = v.flag("always");
    if (const json::Value* fit = v.get("fit")) {
        if (const json::Value* c = fit->get("curvature")) {
            s.curvSet = true;
            for (int i = 0; i < kCurvKinds; ++i) s.curv[i] = c->num(curvKey(Curv(i)), 0);
        }
        readRange(fit->get("span_m"), s.spanM);
        readRange(fit->get("rise_span"), s.riseSpan);
        if (const json::Value* sp = fit->get("support")) {
            s.supportSet = true;
            for (int i = 0; i < 4; ++i) s.support[i] = sp->num(supportKey(Support(i)), 0);
        }
        if (const json::Value* c = fit->get("cantilever_ratio")) {
            s.cantileverMax = c->num("max", -1);
            s.cantileverMin = c->num("min", -1);
        }
        s.floors = fit->num("floors", 0);
        s.centralOpening = fit->num("central_opening", 0);
        s.deviation = fit->num("deviation", 0);
        s.mixed = fit->num("mixed", 0);
        s.fragmented = fit->num("fragmented", 0);
    }
    if (const json::Value* rs = v.get("risks"); rs && rs->isArray())
        for (const auto& r : rs->items) {
            RiskRule rr;
            if (const json::Value* c = r.get("if")) {
                rr.feature = c->str("feature");
                rr.op = c->str("op", ">");
                if (const json::Value* val = c->get("value")) {
                    if (val->isString()) rr.valueText = val->s;
                    else rr.value = val->n;
                }
            }
            rr.text = r.str("text");
            rr.textZh = r.str("text_zh", rr.text);
            s.risks.push_back(std::move(rr));
        }
    if (const json::Value* us = v.get("unsuited"); us && us->isArray())
        for (const auto& u : us->items) s.unsuited.push_back({u.str("text"), u.str("text_zh", u.str("text"))});
    if (const json::Value* ms = v.get("materials"); ms && ms->isArray())
        for (const auto& m : ms->items) {
            MaterialRule mr;
            mr.id = m.str("material");
            mr.isDefault = m.flag("default");
            if (const json::Value* sz = m.get("sizes"); sz && sz->isArray())
                for (const auto& z : sz->items) {
                    SizeRule r;
                    r.member = z.str("member");
                    r.memberZh = z.str("member_zh", r.member);
                    r.of = z.str("of", "span");
                    const json::Value* pair = z.get(r.of == "fixed" ? "mm" : "divisor");
                    if (pair && pair->isArray() && pair->items.size() == 2) r.lo = pair->items[0].n, r.hi = pair->items[1].n;
                    r.minMm = z.num("min_mm", 0);
                    r.by = z.str("by");
                    mr.sizes.push_back(std::move(r));
                }
            s.materials.push_back(std::move(mr));
        }
    if (const json::Value* d = v.get("draw")) s.draw = *d;
    if (const json::Value* q = v.get("quick")) s.quick = *q;
    if (const json::Value* rf = v.get("references"); rf && rf->isArray())
        for (const auto& r : rf->items) {
            Reference x;
            x.name = r.str("name");
            x.author = r.str("author");
            x.year = int(r.num("year", 0));
            x.note = r.str("note");
            x.noteZh = r.str("note_zh", x.note);
            x.why = r.str("why");  // card 52E: one line on why it stands for the system
            x.whyZh = r.str("why_zh", x.why);
            s.references.push_back(std::move(x));
        }
    return s;
}

// ------------------------------------------------------------------ geometry helpers

struct V2 {
    double x = 0, y = 0;
};
double cross(const V2& o, const V2& a, const V2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

std::vector<V2> convexHull(std::vector<V2> p)
{
    std::sort(p.begin(), p.end(), [](const V2& a, const V2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    p.erase(std::unique(p.begin(), p.end(), [](const V2& a, const V2& b) { return a.x == b.x && a.y == b.y; }), p.end());
    if (p.size() < 3) return p;
    std::vector<V2> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    return h;
}
double polyArea(const std::vector<V2>& h)
{
    double a = 0;
    for (size_t i = 0; i < h.size(); ++i) {
        const V2 &p = h[i], &q = h[(i + 1) % h.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return std::fabs(a) / 2;
}
double polyPerimeter(const std::vector<V2>& h)
{
    double s = 0;
    for (size_t i = 0; i < h.size(); ++i) s += std::hypot(h[(i + 1) % h.size()].x - h[i].x, h[(i + 1) % h.size()].y - h[i].y);
    return s;
}
// Distance from a point to a segment, and the nearest point.
double segDist(const V2& p, const V2& a, const V2& b, V2* nearest = nullptr)
{
    const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    double t = l2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const V2 q{a.x + t * dx, a.y + t * dy};
    if (nearest) *nearest = q;
    return std::hypot(p.x - q.x, p.y - q.y);
}
// Inside a counter-clockwise convex polygon.
bool insideHull(const std::vector<V2>& h, const V2& p)
{
    for (size_t i = 0; i < h.size(); ++i)
        if (cross(h[i], h[(i + 1) % h.size()], p) < 0) return false;
    return true;
}
double hullDist(const std::vector<V2>& h, const V2& p, V2* nearest)
{
    if (h.size() == 1) {
        if (nearest) *nearest = h[0];
        return std::hypot(p.x - h[0].x, p.y - h[0].y);
    }
    double best = 1e300;
    const size_t n = h.size() == 2 ? 1 : h.size();
    for (size_t i = 0; i < n; ++i) {
        V2 q;
        const double d = segDist(p, h[i], h[(i + 1) % h.size()], &q);
        if (d < best) best = d, *nearest = q;
    }
    return best;
}

struct Tri {
    std::array<int, 3> v;
    int piece = 0;
    ON_3dVector n;
    double area = 0;
    bool ground = false;
    double k1 = 0, k2 = 0;
    Curv kind = Curv::Flat;
};

struct Soup {
    std::vector<ON_3dPoint> v;
    std::vector<Tri> t;
};

void addMesh(Soup& s, const ON_Mesh& m, int piece)
{
    const int base = int(s.v.size());
    for (int i = 0; i < m.m_V.Count(); ++i) s.v.push_back(ON_3dPoint(m.m_V[i]));
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        auto add = [&](int a, int b, int c) {
            Tri t;
            t.v = {base + a, base + b, base + c};
            t.piece = piece;
            s.t.push_back(t);
        };
        add(f.vi[0], f.vi[1], f.vi[2]);
        if (f.IsQuad()) add(f.vi[0], f.vi[2], f.vi[3]);
    }
}

// Merges vertices at the same place (a mesh read from a file is often not welded) and drops degenerate triangles.
void weld(Soup& s, double q)
{
    std::map<std::array<long long, 3>, int> at;
    std::vector<int> map(s.v.size());
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < s.v.size(); ++i) {
        const std::array<long long, 3> key = {std::llround(s.v[i].x / q), std::llround(s.v[i].y / q), std::llround(s.v[i].z / q)};
        auto [it, fresh] = at.emplace(key, int(out.size()));
        if (fresh) out.push_back(s.v[i]);
        map[i] = it->second;
    }
    s.v = std::move(out);
    std::vector<Tri> kept;
    for (Tri t : s.t) {
        for (int& i : t.v) i = map[size_t(i)];
        if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[0] == t.v[2]) continue;
        const ON_3dVector c = ON_CrossProduct(s.v[size_t(t.v[1])] - s.v[size_t(t.v[0])], s.v[size_t(t.v[2])] - s.v[size_t(t.v[0])]);
        t.area = c.Length() / 2;
        if (!(t.area > 0)) continue;
        t.n = c / (2 * t.area);
        kept.push_back(t);
    }
    s.t = std::move(kept);
}

long long edgeKey(int a, int b) { return (static_cast<long long>(std::min(a, b)) << 32) | static_cast<unsigned>(std::max(a, b)); }

int findRoot(std::vector<int>& p, int i)
{
    while (p[size_t(i)] != i) i = p[size_t(i)] = p[size_t(p[size_t(i)])];
    return i;
}

// The second fundamental form of a triangle from its corner normals (after Rusinkiewicz's per-face estimate): the
// change of the normal along each side, fitted in the face's frame; its eigenvalues are the principal curvatures.
void faceCurvature(const ON_3dPoint p[3], const ON_3dVector n[3], const ON_3dVector& nf, double& k1, double& k2)
{
    ON_3dVector u = p[1] - p[0];
    if (!u.Unitize()) {
        k1 = k2 = 0;
        return;
    }
    const ON_3dVector v = ON_CrossProduct(nf, u);
    double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}, b[3] = {0, 0, 0};
    auto row = [&](double r0, double r1, double r2, double rhs) {
        const double r[3] = {r0, r1, r2};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) A[i][j] += r[i] * r[j];
            b[i] += r[i] * rhs;
        }
    };
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        const ON_3dVector e = p[j] - p[i], dn = n[j] - n[i];
        const double eu = e * u, ev = e * v;
        row(eu, ev, 0, dn * u);
        row(0, eu, ev, dn * v);
    }
    // Solve A x = b (3x3, Cramer).
    auto det3 = [](double m[3][3]) {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    };
    const double d = det3(A);
    if (!(std::fabs(d) > 1e-300)) {
        k1 = k2 = 0;
        return;
    }
    double x[3];
    for (int c = 0; c < 3; ++c) {
        double M[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) M[i][j] = j == c ? b[i] : A[i][j];
        x[c] = det3(M) / d;
    }
    const double H = (x[0] + x[2]) / 2, disc = std::sqrt(((x[0] - x[2]) / 2) * ((x[0] - x[2]) / 2) + x[1] * x[1]);
    k1 = H + disc;
    k2 = H - disc;
}

// Heights of a terrain at plan points: its triangles bucketed on a plan grid.
class TerrainHeights {
public:
    explicit TerrainHeights(const ON_Geometry& g)
    {
        ON_Mesh m;
        if (const auto* b = ON_Brep::Cast(&g)) m = closedMesh(*b, meshQuality(*b, 0));
        else if (const auto* mm = ON_Mesh::Cast(&g)) m = *mm;
        else if (const auto* e = ON_Extrusion::Cast(&g)) {
            if (ON_Brep* b = e->BrepForm()) {
                m = closedMesh(*b, meshQuality(*b, 0));
                delete b;
            }
        } else if (const auto* sd = ON_SubD::Cast(&g)) {
            m = subdSurfaceMesh(*sd);
        }
        for (int i = 0; i < m.m_F.Count(); ++i) {
            const ON_MeshFace& f = m.m_F[i];
            m_t.push_back({ON_3dPoint(m.m_V[f.vi[0]]), ON_3dPoint(m.m_V[f.vi[1]]), ON_3dPoint(m.m_V[f.vi[2]])});
            if (f.IsQuad()) m_t.push_back({ON_3dPoint(m.m_V[f.vi[0]]), ON_3dPoint(m.m_V[f.vi[2]]), ON_3dPoint(m.m_V[f.vi[3]])});
        }
        for (const auto& t : m_t)
            for (const auto& p : t) m_box.Set(p, true);
        if (m_t.empty()) return;
        m_cells.assign(size_t(kN * kN), {});
        for (size_t i = 0; i < m_t.size(); ++i) {
            ON_BoundingBox tb;
            for (const auto& p : m_t[i]) tb.Set(p, true);
            const int x0 = cell(tb.m_min.x, 0), x1 = cell(tb.m_max.x, 0), y0 = cell(tb.m_min.y, 1), y1 = cell(tb.m_max.y, 1);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) m_cells[size_t(y * kN + x)].push_back(int(i));
        }
    }
    bool empty() const { return m_t.empty(); }
    // NaN outside it.
    double at(double x, double y) const
    {
        if (m_t.empty() || x < m_box.m_min.x || x > m_box.m_max.x || y < m_box.m_min.y || y > m_box.m_max.y) return kNaN;
        double best = kNaN;
        for (int i : m_cells[size_t(cell(y, 1) * kN + cell(x, 0))]) {
            const auto& t = m_t[size_t(i)];
            const double d = (t[1].y - t[2].y) * (t[0].x - t[2].x) + (t[2].x - t[1].x) * (t[0].y - t[2].y);
            if (std::fabs(d) < 1e-300) continue;
            const double a = ((t[1].y - t[2].y) * (x - t[2].x) + (t[2].x - t[1].x) * (y - t[2].y)) / d;
            const double b = ((t[2].y - t[0].y) * (x - t[2].x) + (t[0].x - t[2].x) * (y - t[2].y)) / d;
            const double c = 1 - a - b;
            const double e = -1e-9;
            if (a < e || b < e || c < e) continue;
            const double z = a * t[0].z + b * t[1].z + c * t[2].z;
            if (std::isnan(best) || z > best) best = z;
        }
        return best;
    }

private:
    static constexpr int kN = 64;
    std::vector<std::array<ON_3dPoint, 3>> m_t;
    std::vector<std::vector<int>> m_cells;
    ON_BoundingBox m_box;
    int cell(double v, int axis) const
    {
        const double lo = axis ? m_box.m_min.y : m_box.m_min.x, hi = axis ? m_box.m_max.y : m_box.m_max.x;
        const double t = hi > lo ? (v - lo) / (hi - lo) : 0;
        return std::clamp(int(t * kN), 0, kN - 1);
    }
};

double rangeFit(double v, const Range& r)
{
    if (!r.set || std::isnan(v)) return 0;
    if (v >= r.bestLo && v <= r.bestHi) return 1;
    if (v < r.bestLo) {
        if (v >= r.min) return r.bestLo > r.min ? (v - r.min) / (r.bestLo - r.min) : 1;
        return -std::min(1.0, (r.min - v) / std::max(r.min, 1e-9));
    }
    if (v <= r.max) return r.max > r.bestHi ? (r.max - v) / (r.max - r.bestHi) : 1;
    return -std::min(1.0, (v - r.max) / std::max(r.max, 1e-9));
}

std::string supportText(const Features& f, bool zh)
{
    switch (f.support) {
    case Support::Edge: return zh ? "沿边连续落地" : "supported along its edges";
    case Support::Points:
        return zh ? std::to_string(f.supportCount) + " 个点落地" : "on " + std::to_string(f.supportCount) + (f.supportCount == 1 ? " point" : " points");
    case Support::Little: return zh ? "只有一小块落地（悬浮、悬挑）" : "touching the ground over a small part only (floating, cantilevered)";
    case Support::None: return zh ? "没有落地" : "not touching the ground";
    }
    return {};
}

std::string fill(std::string text, const Features& f, double mpu)
{
    text = replaceAll(text, "{span}", metres(f.span * mpu));
    text = replaceAll(text, "{rise}", metres(f.rise * mpu));
    text = replaceAll(text, "{height}", metres(f.height * mpu));
    text = replaceAll(text, "{rise_span}", ratioText(f.riseSpan));
    text = replaceAll(text, "{cantilever}", metres(f.cantilever * mpu));
    text = replaceAll(text, "{cantilever_ratio}", fmt("%.1f", f.cantileverRatio));
    text = replaceAll(text, "{opening}", percent(f.openingShare));
    text = replaceAll(text, "{supports}", std::to_string(f.supportCount));
    text = replaceAll(text, "{spacing}", metres(f.supportSpacing * mpu));
    for (int i = 0; i < kCurvKinds; ++i) text = replaceAll(text, std::string("{") + curvKey(Curv(i)) + "}", percent(f.share[i]));
    return text;
}

bool ruleHolds(const RiskRule& r, const Features& f, double mpu)
{
    if (r.feature == "support") {
        const bool same = r.valueText == supportKey(f.support);
        return r.op == "!=" ? !same : same;
    }
    const double v = f.value(r.feature, mpu);
    if (std::isnan(v)) return false;
    if (r.op == ">") return v > r.value;
    if (r.op == ">=") return v >= r.value;
    if (r.op == "<") return v < r.value;
    if (r.op == "<=") return v <= r.value;
    if (r.op == "==") return v == r.value;
    if (r.op == "!=") return v != r.value;
    return false;
}

const char* materialZh(const std::string& m)
{
    if (m == "steel") return "钢";
    if (m == "timber") return "木";
    if (m == "concrete") return "混凝土";
    if (m == "membrane") return "膜";
    if (m == "cable") return "索";
    if (m == "glass") return "玻璃";
    return "";
}

void sizesOf(const System& s, const Features& f, double mpu, const std::string& wanted, Candidate& c)
{
    const MaterialRule* m = s.material(wanted);
    if (!m) return;
    c.material = m->id;
    for (const SizeRule& r : m->sizes) {
        std::string value, how;
        if (r.of == "fixed") {
            value = fmt("%.0f", r.lo) + "–" + fmt("%.0f mm", r.hi);
        } else {
            const double base = (r.of == "cantilever" ? f.cantilever : r.of == "rise" ? f.rise : f.span) * mpu;
            if (!(base > 0) || !(r.lo > 0) || !(r.hi > 0)) continue;
            double a = base / r.lo, b = base / r.hi;
            if (r.minMm > 0) a = std::max(a, r.minMm / 1000), b = std::max(b, r.minMm / 1000);
            value = (std::fabs(a - b) < 1e-9 ? sizeText(a) : sizeText(std::min(a, b)) + "–" + sizeText(std::max(a, b)));
            how = r.of + "/" + fmt("%g", r.lo) + "–" + r.of + "/" + fmt("%g", r.hi);
        }
        const std::string ofZh = r.of == "cantilever" ? "悬挑" : r.of == "rise" ? "矢高" : "跨度";
        c.sizes.push_back(r.member + ": " + value + (how.empty() ? "" : " (" + how + ")"));
        c.sizesZh.push_back(r.memberZh + "：" + value +
                            (how.empty() ? "" : "（" + ofZh + "/" + fmt("%g", r.lo) + "～" + ofZh + "/" + fmt("%g", r.hi) + "）"));
    }
}

Candidate score(const System& s, const Features& f, double mpu, const std::string& material)
{
    Candidate c;
    c.system = &s;
    struct Term {
        double value, weight;
        std::string en, zh;
    };
    std::vector<Term> terms;
    // Curvature: the shares times the system's liking for each kind.
    int dominant = 0;
    for (int i = 1; i < kCurvKinds; ++i)
        if (f.share[i] > f.share[dominant]) dominant = i;
    if (s.curvSet) {
        double v = 0;
        for (int i = 0; i < kCurvKinds; ++i) v += f.share[i] * s.curv[i];
        terms.push_back({v, 0.40, std::string(curvName(Curv(dominant))) + " " + percent(f.share[dominant]),
                         std::string(curvNameZh(Curv(dominant))) + "占 " + percent(f.share[dominant])});
    }
    const bool spanKnown = f.span > 0;
    if (spanKnown && s.spanM.set) {
        const double sm = f.span * mpu;
        terms.push_back({rangeFit(sm, s.spanM), 0.15, "span " + metres(sm) + " (its usual " + fmt("%g", s.spanM.bestLo) + "–" + fmt("%g m)", s.spanM.bestHi),
                         "跨度 " + metres(sm) + "（常见 " + fmt("%g", s.spanM.bestLo) + "～" + fmt("%g 米）", s.spanM.bestHi)});
    }
    if (spanKnown && s.riseSpan.set)
        terms.push_back({rangeFit(f.riseSpan, s.riseSpan), 0.10, "rise/span " + ratioText(f.riseSpan), "矢跨比 " + ratioText(f.riseSpan)});
    if (s.supportSet) terms.push_back({s.support[int(f.support)], 0.15, supportText(f, false), supportText(f, true)});
    {
        const double r = f.cantileverRatio;
        const std::string en = f.cantilever > 0 ? "cantilever " + metres(f.cantilever * mpu) + " (" + fmt("%.1f", r) + "× its back span)" : "no cantilever";
        const std::string zh = f.cantilever > 0 ? "悬挑 " + metres(f.cantilever * mpu) + "（悬挑比 " + fmt("%.1f", r) + "）" : "没有悬挑";
        if (s.cantileverMin >= 0) terms.push_back({r >= s.cantileverMin ? 1.0 : -0.5 + 1.5 * r / std::max(s.cantileverMin, 1e-9), 0.15, en, zh});
        else if (s.cantileverMax >= 0)
            terms.push_back({r <= s.cantileverMax ? 0.3 : -std::min(1.0, (r - s.cantileverMax) / std::max(s.cantileverMax, 0.1)), 0.15, en, zh});
    }
    if (f.use == Use::Floors && s.floors != 0) terms.push_back({s.floors, 0.15, "floors inside", "里面有楼层"});
    if (f.use == Use::Roof && s.floors > 0) terms.push_back({-0.3 * s.floors, 0.15, "a roof only", "只有屋顶"});
    if (f.centralOpening && s.centralOpening != 0)
        terms.push_back({s.centralOpening, 0.15, "a big opening in the middle (" + percent(f.openingShare) + ")", "中间开大洞（" + percent(f.openingShare) + "）"});
    if (f.deviation >= 0 && s.deviation != 0)
        // Card 52B: a large deviation weighs more (up to 0.6): the form works in bending, whatever its curvature says.
        terms.push_back({s.deviation * (f.deviation - 0.5) * 2, 0.20 + 0.40 * std::clamp((f.deviation - 0.5) * 2, 0.0, 1.0), "deviation from a compression form " + percent(f.deviation),
                         "离只受压形状的偏差 " + percent(f.deviation)});
    {
        const double mixed = std::clamp((0.75 - f.share[dominant]) / 0.5, 0.0, 1.0);
        if (mixed > 0 && s.mixed != 0) terms.push_back({s.mixed * mixed, 0.15, "mixed curvature", "曲率类型混杂"});
    }
    if (f.fragmented && s.fragmented != 0) terms.push_back({s.fragmented, 0.10, "a fragmented form", "形体很碎"});
    double total = 0;
    for (const Term& t : terms) total += t.value * t.weight;
    c.score = std::clamp(50 + 50 * total, 0.0, 100.0);
    // Reasons: the strongest good terms; risks: the system's own rules that hold, then the worst terms.
    std::vector<const Term*> good, bad;
    for (const Term& t : terms) (t.value > 0.25 ? good : bad).push_back(&t);
    std::sort(good.begin(), good.end(), [](const Term* a, const Term* b) { return a->value * a->weight > b->value * b->weight; });
    std::sort(bad.begin(), bad.end(), [](const Term* a, const Term* b) { return a->value * a->weight < b->value * b->weight; });
    std::string en, zh;
    for (size_t i = 0; i < good.size() && i < 3; ++i) {
        en += (i ? ", " : "") + good[i]->en;
        zh += (i ? "，" : "") + good[i]->zh;
    }
    if (!en.empty()) {
        en[0] = char(std::toupper(static_cast<unsigned char>(en[0])));
        c.reasons.push_back(en + (s.why.empty() ? "." : ": " + fill(s.why, f, mpu)));
        c.reasonsZh.push_back(zh + (s.whyZh.empty() ? "。" : "——" + fill(s.whyZh, f, mpu)));
    } else {
        c.reasons.push_back(fill(s.why, f, mpu));
        c.reasonsZh.push_back(fill(s.whyZh, f, mpu));
    }
    for (const RiskRule& r : s.risks)
        if (c.risks.size() < 2 && ruleHolds(r, f, mpu)) {
            c.risks.push_back(fill(r.text, f, mpu));
            c.risksZh.push_back(fill(r.textZh, f, mpu));
        }
    for (const Term* t : bad)
        if (c.risks.size() < 2 && t->value < -0.2) {
            std::string e = t->en;
            e[0] = char(std::toupper(static_cast<unsigned char>(e[0])));
            c.risks.push_back(e + ": outside what it usually suits.");
            c.risksZh.push_back(t->zh + "：超出它通常适合的范围。");
        }
    sizesOf(s, f, mpu, material, c);
    return c;
}

std::string lowerAscii(std::string s)
{
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

}  // namespace

// ------------------------------------------------------------------ names

const char* curvKey(Curv c)
{
    switch (c) {
    case Curv::Positive: return "positive";
    case Curv::Negative: return "negative";
    case Curv::Single: return "single";
    case Curv::Flat: return "flat";
    }
    return "";
}
const char* curvName(Curv c)
{
    switch (c) {
    case Curv::Positive: return "positive Gaussian (dome)";
    case Curv::Negative: return "negative Gaussian (saddle)";
    case Curv::Single: return "single curvature (vault, ruled)";
    case Curv::Flat: return "nearly flat";
    }
    return "";
}
const char* curvNameZh(Curv c)
{
    switch (c) {
    case Curv::Positive: return "正高斯曲率（穹顶）";
    case Curv::Negative: return "负高斯曲率（马鞍）";
    case Curv::Single: return "单曲（筒形、直纹）";
    case Curv::Flat: return "近平";
    }
    return "";
}
ON_Color curvColor(Curv c)
{
    switch (c) {
    case Curv::Positive: return ON_Color(214, 112, 84);   // warm terracotta
    case Curv::Negative: return ON_Color(86, 132, 178);   // slate blue
    case Curv::Single: return ON_Color(222, 182, 72);     // ochre
    case Curv::Flat: return ON_Color(206, 209, 205);      // light grey
    }
    return ON_Color::Black;
}
const char* supportKey(Support s)
{
    switch (s) {
    case Support::Edge: return "edge";
    case Support::Points: return "points";
    case Support::Little: return "little";
    case Support::None: return "none";
    }
    return "";
}

const char* conceptNote() { return "Concept only, to be confirmed by a structural engineer. 概念方案，需结构工程师确认。"; }

std::string ratioText(double r)
{
    if (!(r > 0)) return "0";
    if (r >= 1) return fmt("%.1f", r);
    const double d = 1 / r;
    return std::fabs(d - std::round(d)) < 0.05 ? "1/" + fmt("%.0f", d) : "1/" + fmt("%.1f", d);
}

double Features::value(const std::string& n, double mpu) const
{
    for (int i = 0; i < kCurvKinds; ++i)
        if (n == std::string("share_") + curvKey(Curv(i))) return share[i];
    if (n == "span_m") return span > 0 ? span * mpu : kNaN;
    if (n == "rise_m") return rise * mpu;
    if (n == "height_m") return height * mpu;
    if (n == "rise_span") return span > 0 ? riseSpan : kNaN;
    if (n == "cantilever_m") return cantilever * mpu;
    if (n == "cantilever_ratio") return cantileverRatio;
    if (n == "support_count") return supportCount;
    if (n == "support_spacing_m") return supportSpacing * mpu;
    if (n == "opening_share") return openingShare;
    if (n == "central_opening") return centralOpening ? 1 : 0;
    if (n == "floors") return use == Use::Unknown ? kNaN : use == Use::Floors ? 1 : 0;
    if (n == "fragmented") return fragmented ? 1 : 0;
    if (n == "open") return open ? 1 : 0;
    if (n == "deviation") return deviation >= 0 ? deviation : kNaN;
    if (n == "mixed") return 1 - *std::max_element(share, share + kCurvKinds);
    return kNaN;
}

// ------------------------------------------------------------------ the library

const MaterialRule* System::material(const std::string& id) const
{
    const MaterialRule* def = nullptr;
    for (const MaterialRule& m : materials) {
        if (!id.empty() && m.id == id) return &m;
        if (m.isDefault && !def) def = &m;
    }
    return def ? def : materials.empty() ? nullptr : &materials.front();
}

const System* Library::find(const std::string& idOrName) const
{
    const std::string w = lowerAscii(idOrName);
    for (const System& s : systems)
        if (lowerAscii(s.id) == w || lowerAscii(s.name) == w || s.nameZh == idOrName) return &s;
    return nullptr;
}

const std::string& builtInSchemaText()
{
    static const std::string text = [] {
        for (const BuiltInText& t : kSystemTexts)
            if (std::string(t.name) == "schema") return std::string(t.text);
        return std::string();
    }();
    return text;
}

std::vector<std::string> validate(const json::Value& schema, const json::Value& doc, const std::string& where)
{
    std::vector<std::string> out;
    check(schema, schema, doc, where, out);
    return out;
}

Library loadLibrary(const std::vector<std::pair<std::string, std::string>>& files, const std::string& schemaText)
{
    Library lib;
    std::string why;
    const auto schema = json::parse(schemaText.empty() ? builtInSchemaText() : schemaText, &why);
    if (!schema) {
        lib.errors.push_back("schema.json: not valid JSON: " + why);
        return lib;
    }
    std::set<std::string> ids;
    for (const auto& [name, text] : files) {
        const auto v = json::parse(text, &why);
        if (!v) {
            lib.errors.push_back(name + ": not valid JSON: " + why);
            continue;
        }
        const auto problems = validate(*schema, *v);
        if (!problems.empty()) {
            for (const auto& p : problems) lib.errors.push_back(name + ": " + p);
            continue;
        }
        System s = readSystem(*v, name);
        if (!ids.insert(s.id).second) {
            lib.errors.push_back(name + ": id: \"" + s.id + "\" is used by another system");
            continue;
        }
        int defaults = 0;
        for (const auto& m : s.materials) defaults += m.isDefault ? 1 : 0;
        if (defaults != 1) {
            lib.errors.push_back(name + ": materials: exactly one material must be \"default\": true (has " + std::to_string(defaults) + ")");
            continue;
        }
        lib.systems.push_back(std::move(s));
    }
    return lib;
}

const Library& builtInLibrary()
{
    static const Library lib = [] {
        std::vector<std::pair<std::string, std::string>> files;
        for (const BuiltInText& t : kSystemTexts)
            if (std::string(t.name) != "schema") files.emplace_back(std::string(t.name) + ".json", t.text);
        return loadLibrary(files);
    }();
    return lib;
}

// ------------------------------------------------------------------ reading the form

Result suggest(const Request& rq, const Library& lib)
{
    Result r;
    r.metersPerUnit = rq.metersPerUnit > 0 ? rq.metersPerUnit : 0.001;
    const double mpu = r.metersPerUnit;
    Features& f = r.f;
    f.use = rq.use;
    f.deviation = rq.deviation;
    // ---- mesh the forms
    Soup soup;
    int skipped = 0, piece = 0, brepFaces = 0;
    for (const auto& g : rq.forms) {
        if (!g) continue;
        ON_Mesh m;
        if (const auto* b = ON_Brep::Cast(g.get())) {
            MeshSettings set = meshQuality(*b, 0);
            set.maxAngle = 10;
            m = closedMesh(*b, set);
            f.faces += b->m_F.Count();
            brepFaces += b->m_F.Count();
            if (!b->IsSolid()) f.open = true;
        } else if (const auto* e = ON_Extrusion::Cast(g.get())) {
            if (ON_Brep* b = e->BrepForm()) {
                MeshSettings set = meshQuality(*b, 0);
                set.maxAngle = 10;
                m = closedMesh(*b, set);
                f.faces += b->m_F.Count();
                brepFaces += b->m_F.Count();
                if (!b->IsSolid()) f.open = true;
                delete b;
            }
        } else if (const auto* mm = ON_Mesh::Cast(g.get())) {
            m = *mm;
            f.faces += mm->m_F.Count();
        } else if (const auto* sd = ON_SubD::Cast(g.get())) {
            m = subdSurfaceMesh(*sd);
            f.faces += int(sd->FaceCount());
        } else {
            ++skipped;
            continue;
        }
        if (m.m_F.Count() == 0) {
            ++skipped;
            continue;
        }
        addMesh(soup, m, piece++);
    }
    if (soup.t.empty()) {
        r.error = skipped ? "StructureSuggest reads surfaces, polysurfaces, SubD and meshes; nothing of these was given."
                          : "StructureSuggest: select the form (surfaces, polysurfaces, SubD or meshes).";
        return r;
    }
    ON_BoundingBox box;
    for (const auto& p : soup.v) box.Set(p, true);
    f.size = std::max(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y);
    if (!(f.size > 0)) f.size = std::max(box.Diagonal().Length(), 1e-9);
    weld(soup, f.size * 1e-6);
    if (soup.t.empty()) {
        r.error = "StructureSuggest: the form's mesh has no area.";
        return r;
    }
    const size_t nv = soup.v.size(), nt = soup.t.size();
    f.triangles = int(nt);
    // ---- adjacency
    std::unordered_map<long long, std::vector<int>> edges;
    edges.reserve(nt * 2);
    for (size_t i = 0; i < nt; ++i)
        for (int k = 0; k < 3; ++k) edges[edgeKey(soup.t[i].v[size_t(k)], soup.t[i].v[size_t((k + 1) % 3)])].push_back(int(i));
    std::vector<std::vector<int>> around(nv);
    for (size_t i = 0; i < nt; ++i)
        for (int k = 0; k < 3; ++k) around[size_t(soup.t[i].v[size_t(k)])].push_back(int(i));
    // Pieces (by shared sides).
    {
        std::vector<int> parent(nt);
        std::iota(parent.begin(), parent.end(), 0);
        for (const auto& [k, ts] : edges)
            for (size_t j = 1; j < ts.size(); ++j) parent[size_t(findRoot(parent, ts[j]))] = findRoot(parent, ts[0]);
        std::set<int> roots;
        for (size_t i = 0; i < nt; ++i) roots.insert(findRoot(parent, int(i)));
        f.pieces = int(roots.size());
        for (size_t i = 0; i < nt; ++i) soup.t[i].piece = findRoot(parent, int(i));
    }
    // ---- ground
    std::unique_ptr<TerrainHeights> terrain;
    if (rq.terrain) {
        terrain = std::make_unique<TerrainHeights>(*rq.terrain);
        if (terrain->empty()) terrain.reset();
    }
    f.onTerrain = bool(terrain);
    f.groundAuto = !rq.groundZ && !terrain;
    f.groundZ = rq.groundZ ? *rq.groundZ : box.m_min.z;
    const double tol = std::max(f.size * 0.002, 1e-9);
    std::vector<char> onGround(nv, 0);
    if (rq.supports.empty())
        for (size_t i = 0; i < nv; ++i) {
            const ON_3dPoint& p = soup.v[i];
            if (terrain) {
                const double z = terrain->at(p.x, p.y);
                onGround[i] = !std::isnan(z) && p.z - z < tol;
            } else {
                onGround[i] = p.z - f.groundZ < tol;
            }
        }
    for (Tri& t : soup.t) t.ground = onGround[size_t(t.v[0])] && onGround[size_t(t.v[1])] && onGround[size_t(t.v[2])] && std::fabs(t.n.z) > 0.9;
    // ---- curvature per triangle (crease-aware corner normals: only faces within 30 degrees count)
    const double creaseCos = std::cos(30 * ON_PI / 180);
    for (size_t i = 0; i < nt; ++i) {
        Tri& t = soup.t[i];
        ON_3dPoint p[3];
        ON_3dVector n[3];
        for (int k = 0; k < 3; ++k) {
            const int vi = t.v[size_t(k)];
            p[k] = soup.v[size_t(vi)];
            ON_3dVector sum(0, 0, 0);
            for (int s : around[size_t(vi)]) {
                const Tri& o = soup.t[size_t(s)];
                if (o.n * t.n >= creaseCos) sum += o.area * o.n;
            }
            n[k] = sum.Unitize() ? sum : t.n;
        }
        faceCurvature(p, n, t.n, t.k1, t.k2);
    }
    // One pass of smoothing over smooth neighbours (mean and Gaussian curvature, then back to principal).
    {
        std::vector<std::pair<double, double>> hk(nt);
        for (size_t i = 0; i < nt; ++i) {
            const Tri& t = soup.t[i];
            double H = t.area * (t.k1 + t.k2) / 2, K = t.area * t.k1 * t.k2, w = t.area;
            for (int k = 0; k < 3; ++k) {
                const auto it = edges.find(edgeKey(t.v[size_t(k)], t.v[size_t((k + 1) % 3)]));
                if (it == edges.end()) continue;
                for (int o : it->second) {
                    const Tri& u = soup.t[size_t(o)];
                    if (size_t(o) == i || u.n * t.n < creaseCos) continue;
                    H += u.area * (u.k1 + u.k2) / 2, K += u.area * u.k1 * u.k2, w += u.area;
                }
            }
            hk[i] = {H / w, K / w};
        }
        for (size_t i = 0; i < nt; ++i) {
            const auto [H, K] = hk[i];
            const double d = std::sqrt(std::max(0.0, H * H - K));
            soup.t[i].k1 = H + d;
            soup.t[i].k2 = H - d;
            // Keep the sign of K (a saddle has H² - K > 0 always; the product of these two is K).
        }
    }
    const double T = 0.35;  // curvature × the form's size below which a direction counts as straight
    double areaRead = 0;
    for (Tri& t : soup.t) {
        const double a = std::fabs(t.k1), b = std::fabs(t.k2);
        const double kmax = std::max(a, b) * f.size, kmin = std::min(a, b) * f.size;
        t.kind = kmax < T ? Curv::Flat : kmin >= T ? (t.k1 * t.k2 > 0 ? Curv::Positive : Curv::Negative) : Curv::Single;
        if (t.ground) continue;
        f.share[int(t.kind)] += t.area;
        areaRead += t.area;
    }
    f.area = areaRead;
    if (areaRead > 0)
        for (double& s : f.share) s /= areaRead;
    // ---- boundaries and openings
    std::vector<std::pair<int, int>> naked;
    for (const auto& [k, ts] : edges)
        if (ts.size() == 1) {
            const Tri& t = soup.t[size_t(ts[0])];
            for (int j = 0; j < 3; ++j) {
                const int a = t.v[size_t(j)], b = t.v[size_t((j + 1) % 3)];
                if (edgeKey(a, b) == k) naked.emplace_back(a, b);
            }
        }
    if (!naked.empty()) f.open = true;
    ON_3dPoint centroid(0, 0, 0);
    for (const Tri& t : soup.t)
        if (!t.ground) centroid += t.area / 3 * (soup.v[size_t(t.v[0])] + soup.v[size_t(t.v[1])] + soup.v[size_t(t.v[2])]);
    if (areaRead > 0) centroid = centroid / areaRead;
    {
        std::unordered_map<int, std::vector<int>> next;
        for (const auto& [a, b] : naked) next[a].push_back(b), next[b].push_back(a);
        std::set<long long> used;
        double holes = 0;
        for (const auto& [a0, b0] : naked) {
            if (used.count(edgeKey(a0, b0))) continue;
            std::vector<int> loop = {a0};
            used.insert(edgeKey(a0, b0));
            int prev = a0, cur = b0;
            for (size_t guard = 0; cur != a0 && guard < naked.size() + 2; ++guard) {
                loop.push_back(cur);
                int nxt = -1;
                for (int c : next[cur])
                    if (c != prev && !used.count(edgeKey(cur, c))) {
                        nxt = c;
                        break;
                    }
                if (nxt < 0) break;
                used.insert(edgeKey(cur, nxt));
                prev = cur, cur = nxt;
            }
            ++f.boundaryLoops;
            bool touches = false;
            for (int i : loop) touches = touches || onGround[size_t(i)];
            if (touches || loop.size() < 3) continue;
            Opening o;
            ON_3dVector newell(0, 0, 0);
            ON_3dPoint c(0, 0, 0);
            for (size_t i = 0; i < loop.size(); ++i) {
                const ON_3dPoint &p = soup.v[size_t(loop[i])], &q = soup.v[size_t(loop[(i + 1) % loop.size()])];
                newell += ON_CrossProduct(ON_3dVector(p), ON_3dVector(q));
                c += p;
                o.loop.push_back(p);
            }
            o.loop.push_back(o.loop.front());
            o.area = newell.Length() / 2;
            o.centre = c / double(loop.size());
            o.central = std::hypot(o.centre.x - centroid.x, o.centre.y - centroid.y) < 0.25 * f.size;
            holes += o.area;
            r.openings.push_back(std::move(o));
        }
        if (holes > 0) f.openingShare = holes / (areaRead + holes);
        for (const Opening& o : r.openings)
            if (o.central && o.area / (areaRead + holes) >= 0.05) f.centralOpening = true;
    }
    // ---- supports
    std::vector<ON_3dPoint> supportPts;  // dense, for distances
    const double h0 = f.size / 50;
    if (!rq.supports.empty()) {
        f.supportsGiven = true;
        for (const ON_3dPoint& p : rq.supports) {
            SupportGroup g;
            g.points = {p};
            g.centre = p;
            r.supports.push_back(g);
            supportPts.push_back(p);
        }
    } else {
        std::vector<std::pair<int, int>> sEdges;
        for (const auto& [k, ts] : edges) {
            const int a = int(k >> 32), b = int(k & 0xffffffff);
            if (!onGround[size_t(a)] || !onGround[size_t(b)]) continue;
            bool rim = ts.size() == 1;
            for (int t : ts) rim = rim || !soup.t[size_t(t)].ground;
            if (rim) sEdges.emplace_back(a, b);
        }
        std::vector<int> parent(nv);
        std::iota(parent.begin(), parent.end(), 0);
        for (const auto& [a, b] : sEdges) parent[size_t(findRoot(parent, a))] = findRoot(parent, b);
        std::vector<char> inEdge(nv, 0), wanted(nv, 0);
        for (const auto& [a, b] : sEdges) inEdge[size_t(a)] = inEdge[size_t(b)] = 1;
        for (size_t i = 0; i < nv; ++i) {
            if (!onGround[i]) continue;
            bool touchesForm = inEdge[i];
            for (int t : around[i]) touchesForm = touchesForm || !soup.t[size_t(t)].ground;
            wanted[i] = touchesForm;
        }
        // Groups by shared ground edges, then near ones merged (a few vertices at one corner).
        std::map<int, std::vector<int>> byRoot;
        for (size_t i = 0; i < nv; ++i)
            if (wanted[i]) byRoot[findRoot(parent, int(i))].push_back(int(i));
        std::vector<std::vector<int>> groups;
        for (auto& [k, g] : byRoot) groups.push_back(g);
        const double merge = 0.02 * f.size;
        for (bool changed = true; changed;) {
            changed = false;
            for (size_t i = 0; i < groups.size() && !changed; ++i)
                for (size_t j = i + 1; j < groups.size() && !changed; ++j) {
                    double best = 1e300;
                    for (int a : groups[i])
                        for (int b : groups[j]) best = std::min(best, soup.v[size_t(a)].DistanceTo(soup.v[size_t(b)]));
                    if (best < merge) {
                        groups[i].insert(groups[i].end(), groups[j].begin(), groups[j].end());
                        groups.erase(groups.begin() + long(j));
                        changed = true;
                    }
                }
        }
        std::map<int, int> groupOf;
        for (size_t g = 0; g < groups.size(); ++g)
            for (int v : groups[g]) groupOf[v] = int(g);
        r.supports.resize(groups.size());
        for (size_t g = 0; g < groups.size(); ++g) {
            ON_3dPoint c(0, 0, 0);
            for (int v : groups[g]) {
                r.supports[g].points.push_back(soup.v[size_t(v)]);
                c += soup.v[size_t(v)];
            }
            r.supports[g].centre = c / double(groups[g].size());
        }
        for (const auto& [a, b] : sEdges) {
            const auto it = groupOf.find(a);
            if (it == groupOf.end()) continue;
            SupportGroup& g = r.supports[size_t(it->second)];
            const ON_Line l(soup.v[size_t(a)], soup.v[size_t(b)]);
            g.lines.push_back(l);
            g.length += l.Length();
            const int n = std::max(1, int(std::ceil(l.Length() / h0)));
            for (int i = 0; i <= n; ++i) supportPts.push_back(l.PointAt(double(i) / n));
        }
        for (SupportGroup& g : r.supports) {
            g.line = g.length > 0.1 * f.size;
            if (g.lines.empty()) supportPts.insert(supportPts.end(), g.points.begin(), g.points.end());
        }
    }
    f.supportCount = int(r.supports.size());
    for (const SupportGroup& g : r.supports) f.supportLength += g.length;
    if (supportPts.size() > 4000) {
        std::vector<ON_3dPoint> thin;
        const size_t step = supportPts.size() / 4000 + 1;
        for (size_t i = 0; i < supportPts.size(); i += step) thin.push_back(supportPts[i]);
        supportPts = std::move(thin);
    }
    // ---- samples over the form (not its faces lying on the ground)
    std::vector<ON_3dPoint> samples;
    {
        double h = h0;
        for (int round = 0; round < 6; ++round) {
            samples.clear();
            for (const Tri& t : soup.t) {
                if (t.ground) continue;
                const ON_3dPoint &a = soup.v[size_t(t.v[0])], &b = soup.v[size_t(t.v[1])], &c = soup.v[size_t(t.v[2])];
                const double e = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
                const int n = std::clamp(int(std::ceil(e / h)), 1, 200);
                for (int i = 0; i < n; ++i)
                    for (int j = 0; i + j < n; ++j) {
                        const double u = (i + 1.0 / 3) / n, v = (j + 1.0 / 3) / n;
                        samples.push_back(a + u * (b - a) + v * (c - a));
                    }
                for (int k = 0; k < 3; ++k) samples.push_back(soup.v[size_t(t.v[size_t(k)])]);
            }
            if (samples.size() <= 60000) break;
            h *= 1.6;
        }
    }
    double topZ = -1e300, lowZ = 1e300;
    for (const ON_3dPoint& p : samples) topZ = std::max(topZ, p.z), lowZ = std::min(lowZ, p.z);
    if (samples.empty()) topZ = box.m_max.z, lowZ = box.m_min.z;
    f.height = std::max(0.0, box.m_max.z - box.m_min.z);
    // ---- span, rise, cantilever
    if (!supportPts.empty()) {
        std::vector<V2> sp;
        double baseZ = 0;
        for (const ON_3dPoint& p : supportPts) sp.push_back({p.x, p.y}), baseZ += p.z;
        baseZ /= double(supportPts.size());
        if (!f.onTerrain && !f.supportsGiven) baseZ = f.groundZ;
        f.rise = std::max(0.0, topZ - baseZ);
        std::vector<V2> footprintPts;
        for (const ON_3dPoint& p : soup.v) footprintPts.push_back({p.x, p.y});
        const std::vector<V2> foot = convexHull(footprintPts), hull = convexHull(sp);
        const double footArea = polyArea(foot), hullArea = hull.size() >= 3 ? polyArea(hull) : 0;
        const bool flatHull = hullArea < 1e-3 * std::max(footArea, f.size * f.size * 1e-2);
        // Nearest support for each sample.
        auto nearest = [&](const ON_3dPoint& p) {
            double best = 1e300;
            for (const ON_3dPoint& s : supportPts) best = std::min(best, (p.x - s.x) * (p.x - s.x) + (p.y - s.y) * (p.y - s.y));
            return std::sqrt(best);
        };
        double diam = 0;
        for (size_t i = 0; i < hull.size(); ++i)
            for (size_t j = i + 1; j < hull.size(); ++j) diam = std::max(diam, std::hypot(hull[i].x - hull[j].x, hull[i].y - hull[j].y));
        std::vector<V2> hullUse = hull;
        if (flatHull && hull.size() > 2) {  // a line of supports: its two far ends
            V2 a = hull[0], b = hull[0];
            for (size_t i = 0; i < hull.size(); ++i)
                for (size_t j = i + 1; j < hull.size(); ++j)
                    if (std::hypot(hull[i].x - hull[j].x, hull[i].y - hull[j].y) >= diam - 1e-12) a = hull[i], b = hull[j];
            hullUse = {a, b};
        }
        std::vector<ON_3dPoint> spanned = samples;
        for (const Opening& o : r.openings) spanned.push_back(o.centre);
        for (const ON_3dPoint& p : spanned) {
            const V2 q{p.x, p.y};
            if (!flatHull && insideHull(hullUse, q)) {
                const double s = 2 * nearest(p);
                if (s > f.span) f.span = s, f.spanAt = p;
            } else {
                V2 nq;
                const double d = hullDist(hullUse, q, &nq);
                if (d > f.cantilever) {
                    f.cantilever = d;
                    f.cantileverAt = p;
                    double back = 0;
                    if (!flatHull) {
                        const double dx = (q.x - nq.x) / d, dy = (q.y - nq.y) / d;
                        double lo = 1e300, hi = -1e300;
                        for (const V2& hpt : hullUse) lo = std::min(lo, hpt.x * dx + hpt.y * dy), hi = std::max(hi, hpt.x * dx + hpt.y * dy);
                        back = hi - lo;
                    } else {
                        back = diam;
                    }
                    f.cantileverRatio = back > 0 ? std::min(10.0, d / back) : 10.0;
                }
            }
        }
        if (flatHull) f.span = diam;
        // Ignore a sliver: a cantilever under 2% of the size is the mesh's own unevenness.
        if (f.cantilever < 0.02 * f.size) f.cantilever = 0, f.cantileverRatio = 0;
        f.riseSpan = f.span > 0 ? f.rise / f.span : 0;
        // Spacing between support groups.
        if (r.supports.size() >= 2)
            for (size_t i = 0; i < r.supports.size(); ++i) {
                double best = 1e300;
                for (size_t j = 0; j < r.supports.size(); ++j) {
                    if (i == j) continue;
                    for (const ON_3dPoint& a : r.supports[i].points)
                        for (const ON_3dPoint& b : r.supports[j].points) best = std::min(best, std::hypot(a.x - b.x, a.y - b.y));
                }
                f.supportSpacing = std::max(f.supportSpacing, best);
            }
        // The kind of support.
        bool allPoints = true;
        for (const SupportGroup& g : r.supports) allPoints = allPoints && !g.line;
        const double hullShare = footArea > 0 ? hullArea / footArea : 0;
        const double lineRatio = polyPerimeter(foot) > 0 ? f.supportLength / polyPerimeter(foot) : 0;
        if (allPoints) f.support = Support::Points;
        else if (hullShare < 0.35) f.support = Support::Little;
        else if (lineRatio >= 0.35) f.support = Support::Edge;
        else f.support = Support::Points;
        if (f.supportsGiven) f.support = Support::Points;
    } else {
        f.support = Support::None;
        f.rise = std::max(0.0, topZ - f.groundZ);
        r.needSupports = true;
    }
    // ---- checks on the form itself
    if (f.pieces > 20 || brepFaces > 300) f.fragmented = true;
    if (nt <= 60000) {
        ON_Mesh m;
        for (size_t i = 0; i < nv; ++i) m.SetVertex(int(i), soup.v[i]);
        for (size_t i = 0; i < nt; ++i) m.SetTriangle(int(i), soup.t[i].v[0], soup.t[i].v[1], soup.t[i].v[2]);
        bool checked = false;
        f.selfIntersecting = !meshSelfIntersections(m, f.size * 1e-6, 3, &checked).empty();
    }
    // ---- the regions, as meshes lifted a hair off the form
    // Card 52E (52A's leftover): the regions' borders follow a smoothed field, not the triangles' own edges (which made
    // them jagged). Each point gets each kind's share of the area round it, smoothed a few times over its neighbours;
    // a kind's region is where its share leads the others' (s_k = w_k - max of the others >= 0), each triangle clipped
    // along that line. The kinds' areas (and so the shares above) are still the triangles' own.
    {
        std::map<int, bool> pieceOpen;
        for (const auto& [a, b] : naked)
            for (int t : around[size_t(a)]) pieceOpen[soup.t[size_t(t)].piece] = true;
        const double lift = 0.002 * f.size;
        std::vector<std::array<double, kCurvKinds>> w(nv, std::array<double, kCurvKinds>{0, 0, 0, 0});
        std::vector<ON_3dVector> vn(nv, ON_3dVector::ZeroVector);
        std::vector<char> used(nv, 0);
        for (const Tri& t : soup.t) {
            if (t.ground) continue;
            ON_3dVector up = t.n;
            if (pieceOpen[t.piece] && up.z < 0) up = -up;
            for (int c = 0; c < 3; ++c) {
                const size_t vi = size_t(t.v[size_t(c)]);
                w[vi][size_t(t.kind)] += t.area;
                vn[vi] += t.area * up;
                used[vi] = 1;
            }
        }
        for (size_t i = 0; i < nv; ++i) {
            double sum = 0;
            for (double x : w[i]) sum += x;
            if (sum > 0)
                for (double& x : w[i]) x /= sum;
            if (!vn[i].Unitize()) vn[i] = ON_3dVector::ZAxis;
        }
        std::vector<std::vector<size_t>> nb(nv);
        for (const Tri& t : soup.t) {
            if (t.ground) continue;
            for (int c = 0; c < 3; ++c) nb[size_t(t.v[size_t(c)])].push_back(size_t(t.v[size_t((c + 1) % 3)]));
        }
        for (int pass = 0; pass < 2; ++pass) {
            auto next = w;
            for (size_t i = 0; i < nv; ++i) {
                if (!used[i] || nb[i].empty()) continue;
                std::array<double, kCurvKinds> acc = w[i];
                for (size_t j : nb[i])
                    for (int k = 0; k < kCurvKinds; ++k) acc[size_t(k)] += w[j][size_t(k)];
                for (int k = 0; k < kCurvKinds; ++k) next[i][size_t(k)] = acc[size_t(k)] / double(nb[i].size() + 1);
            }
            w.swap(next);
        }
        for (int k = 0; k < kCurvKinds; ++k) {
            Region reg;
            reg.kind = Curv(k);
            std::map<int, int> vmap;
            auto lead = [&](size_t vi) {
                double other = -1;
                for (int j = 0; j < kCurvKinds; ++j)
                    if (j != k) other = std::max(other, w[vi][size_t(j)]);
                return w[vi][size_t(k)] - other;
            };
            auto lifted = [&](size_t vi) { return soup.v[vi] + lift * vn[vi]; };
            auto vert = [&](size_t vi) {
                auto it = vmap.find(int(vi));
                if (it != vmap.end()) return it->second;
                const int idx = reg.mesh.m_V.Count();
                reg.mesh.SetVertex(idx, lifted(vi));
                vmap[int(vi)] = idx;
                return idx;
            };
            for (const Tri& t : soup.t) {
                if (t.ground) continue;
                if (int(t.kind) == k) reg.area += t.area;
                double s[3];
                for (int c = 0; c < 3; ++c) s[c] = lead(size_t(t.v[size_t(c)]));
                if (s[0] < 0 && s[1] < 0 && s[2] < 0) continue;
                if (s[0] >= 0 && s[1] >= 0 && s[2] >= 0) {
                    const int v0 = vert(size_t(t.v[0])), v1 = vert(size_t(t.v[1])), v2 = vert(size_t(t.v[2]));  // made in this order on every system
                    reg.mesh.SetTriangle(reg.mesh.m_F.Count(), v0, v1, v2);
                    continue;
                }
                // Clipped along s = 0: the polygon of the part where s >= 0 (three or four corners).
                std::vector<int> poly;
                for (int c = 0; c < 3; ++c) {
                    const int d = (c + 1) % 3;
                    const size_t a = size_t(t.v[size_t(c)]), b = size_t(t.v[size_t(d)]);
                    if (s[c] >= 0) poly.push_back(vert(a));
                    if ((s[c] >= 0) != (s[d] >= 0)) {
                        const double u = s[c] / (s[c] - s[d]);
                        const int idx = reg.mesh.m_V.Count();
                        reg.mesh.SetVertex(idx, lifted(a) + u * (lifted(b) - lifted(a)));
                        poly.push_back(idx);
                    }
                }
                for (size_t q = 1; q + 1 < poly.size(); ++q) reg.mesh.SetTriangle(reg.mesh.m_F.Count(), poly[0], poly[q], poly[q + 1]);
            }
            if (reg.mesh.m_F.Count() == 0) continue;
            reg.mesh.ComputeFaceNormals();
            reg.mesh.ComputeVertexNormals();
            r.regions.push_back(std::move(reg));
        }
    }
    // ---- notes
    auto note = [&](const std::string& en, const std::string& zh) {
        r.notes.push_back(en);
        r.notesZh.push_back(zh);
    };
    if (skipped) note(std::to_string(skipped) + " object(s) skipped: not a surface, polysurface, SubD or mesh.", std::to_string(skipped) + " 个物体跳过：不是曲面、多重曲面、SubD 或网格。");
    if (f.open && f.boundaryLoops > 0)
        note("The form is open (" + std::to_string(f.boundaryLoops) + " boundary loop(s)): read as a surface (a shell or roof), not a closed volume.",
             "形体不封闭（" + std::to_string(f.boundaryLoops) + " 圈边界）：按曲面（壳、屋面）读，不当封闭体量。");
    if (f.selfIntersecting)
        note("The form passes through itself: the shares and spans are rough there; clean it up for a better reading.",
             "形体自相交：那里的面积占比和跨度只是粗读；整理后读得更准。");
    if (f.fragmented)
        note("The form is fragmented (" + std::to_string(f.pieces) + (f.pieces == 1 ? " piece, " : " pieces, ") + std::to_string(f.faces) + " faces): read as one; merge or rebuild it for a cleaner reading.",
             "形体太碎（" + std::to_string(f.pieces) + " 块，" + std::to_string(f.faces) + " 个面）：当一个整体读；合并或重建后读得更清楚。");
    if (r.needSupports)
        note(f.onTerrain ? "No supports found: nothing of the form touches the terrain. Pick the support points (Supports=Pick)."
                         : "No supports found: nothing of the form is within " + metres(tol * mpu) + " of the ground (z = " + fmt("%g", f.groundZ) +
                               "). Pick the support points (Supports=Pick) or give the ground level (Ground=).",
             f.onTerrain ? "没找到落地点：形体没有贴着地形。请点几个支座（Supports=Pick）。"
                         : "没找到落地点：形体没有贴近地面（z = " + fmt("%g", f.groundZ) + "）。请点几个支座（Supports=Pick），或给出地面标高（Ground=）。");
    if (f.centralOpening)
        note("A big opening in the middle (" + percent(f.openingShare) + " of the area) breaks the shell action there: it needs a stiff ring around it.",
             "中间开了大洞（占面积 " + percent(f.openingShare) + "），会破坏那里的壳作用：洞口要一圈刚性环梁。");
    // ---- the candidates
    for (const System& s : lib.systems) r.ranked.push_back(score(s, f, mpu, rq.material));
    std::stable_sort(r.ranked.begin(), r.ranked.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    std::set<size_t> shown;
    const size_t count = rq.count <= 0 ? r.ranked.size() : std::min(r.ranked.size(), size_t(rq.count));
    for (size_t i = 0; i < count; ++i) shown.insert(i);
    for (size_t i = 0; i < r.ranked.size(); ++i)
        if (r.ranked[i].system->always) shown.insert(i);
    for (const std::string& a : rq.add) {
        const System* s = lib.find(a);
        if (!s) {
            r.unknownAdds.push_back(a);
            continue;
        }
        for (size_t i = 0; i < r.ranked.size(); ++i)
            if (r.ranked[i].system == s) {
                if (!shown.count(i)) r.ranked[i].added = true;
                shown.insert(i);
            }
    }
    r.shown.assign(shown.begin(), shown.end());
    r.ok = true;
    return r;
}

// ------------------------------------------------------------------ the report

std::string report(const Result& r, bool zh)
{
    if (!r.ok) return r.error + "\n" + conceptNote();
    const Features& f = r.f;
    const double mpu = r.metersPerUnit;
    std::string s;
    auto line = [&](const std::string& t) { s += t + "\n"; };
    std::string shares;
    for (int i = 0; i < kCurvKinds; ++i)
        shares += (i ? (zh ? "，" : ", ") : "") + std::string(zh ? curvNameZh(Curv(i)) : curvName(Curv(i))) + " " + percent(f.share[i]);
    const std::string ground = f.onTerrain ? (zh ? "地形" : "the terrain")
                                           : (zh ? "地面 z = " : "the ground z = ") + fmt("%g", f.groundZ) + (f.groundAuto ? (zh ? "（最低点）" : " (its lowest point)") : "");
    if (zh) {
        line("结构选型（StructureSuggest）：" + std::to_string(f.pieces) + " 块形体，" + std::to_string(f.triangles) + " 个三角面读过。");
        line("曲率分区：" + shares + "（读过的面积 " + fmt("%.0f", f.area * mpu * mpu) + " 平方米）。");
        if (f.supportsGiven) line("支座：给定的 " + std::to_string(f.supportCount) + " 个点。");
        else if (f.support != Support::None)
            line("支承：" + supportText(f, true) + "（" + std::to_string(f.supportCount) + " 组" +
                 (f.supportLength > 0 ? "，落地边共 " + metres(f.supportLength * mpu) : std::string()) + "），在" + ground + "。");
        if (f.span > 0)
            line("最大无支承跨度 " + metres(f.span * mpu) + "，矢高 " + metres(f.rise * mpu) + "（矢跨比 " + ratioText(f.riseSpan) + "），最大悬挑 " +
                 metres(f.cantilever * mpu) + (f.cantilever > 0 ? "（悬挑比 " + fmt("%.1f", f.cantileverRatio) + "）" : "") +
                 (f.supportSpacing > 0 ? "，支座间距最大 " + metres(f.supportSpacing * mpu) : "") + "。");
        if (!r.openings.empty()) line("开洞：" + std::to_string(r.openings.size()) + " 个，占面积 " + percent(f.openingShare) + (f.centralOpening ? "，在中间" : "") + "。");
        line(std::string("用途：") + (f.use == Use::Floors ? "里面有楼层" : f.use == Use::Roof ? "只有屋顶" : "没给（按只有屋顶读）") + "。");
    } else {
        line("StructureSuggest: " + std::to_string(f.pieces) + (f.pieces == 1 ? " piece, " : " pieces, ") + std::to_string(f.triangles) + " triangles read.");
        line("Curvature: " + shares + " (area read " + fmt("%.0f", f.area * mpu * mpu) + " m²).");
        if (f.supportsGiven) line("Supports: the " + std::to_string(f.supportCount) + " points given.");
        else if (f.support != Support::None)
            line("Supports: " + supportText(f, false) + " (" + std::to_string(f.supportCount) + (f.supportCount == 1 ? " group" : " groups") +
                 (f.supportLength > 0 ? ", " + metres(f.supportLength * mpu) + " of ground edges" : std::string()) + ") on " + ground + ".");
        if (f.span > 0)
            line("Largest unsupported span " + metres(f.span * mpu) + ", rise " + metres(f.rise * mpu) + " (rise/span " + ratioText(f.riseSpan) +
                 "), largest cantilever " + metres(f.cantilever * mpu) + (f.cantilever > 0 ? " (" + fmt("%.1f", f.cantileverRatio) + "× its back span)" : "") +
                 (f.supportSpacing > 0 ? ", supports up to " + metres(f.supportSpacing * mpu) + " apart" : "") + ".");
        if (!r.openings.empty())
            line("Openings: " + std::to_string(r.openings.size()) + ", " + percent(f.openingShare) + " of the area" + (f.centralOpening ? ", in the middle" : "") + ".");
        line(std::string("Use: ") + (f.use == Use::Floors ? "floors inside" : f.use == Use::Roof ? "a roof only" : "not given (read as a roof only)") + ".");
    }
    for (size_t i = 0; i < r.notes.size(); ++i) line((zh ? "注意：" : "Note: ") + (zh ? r.notesZh[i] : r.notes[i]));
    for (const std::string& a : r.unknownAdds) line(zh ? "没有叫“" + a + "”的体系。" : "No system called \"" + a + "\".");
    line(zh ? "候选结构（列出 " + std::to_string(r.shown.size()) + " 种，共 " + std::to_string(r.ranked.size()) + " 种；Show=All 列出全部）："
            : "Candidates (" + std::to_string(r.shown.size()) + " of " + std::to_string(r.ranked.size()) + "; Show=All lists them all):");
    int n = 0;
    for (size_t i : r.shown) {
        const Candidate& c = r.ranked[i];
        const System& sy = *c.system;
        ++n;
        if (zh) {
            line(std::to_string(n) + ". " + sy.nameZh + "（" + sy.id + "，得分 " + fmt("%.0f", c.score) + (c.added ? "，手动加的" : "") + "）：" +
                 (c.reasonsZh.empty() ? "" : c.reasonsZh[0]));
            for (const auto& k : c.risksZh) line("   风险：" + k);
            if (!c.sizesZh.empty()) {
                std::string z;
                for (const auto& x : c.sizesZh) z += (z.empty() ? "" : "；") + x;
                line("   经验尺寸（" + std::string(materialZh(c.material)) + "）：" + z);
            }
        } else {
            line(std::to_string(n) + ". " + sy.name + " (" + sy.id + ", score " + fmt("%.0f", c.score) + (c.added ? ", added" : "") + "): " +
                 (c.reasons.empty() ? "" : c.reasons[0]));
            for (const auto& k : c.risks) line("   Risk: " + k);
            if (!c.sizes.empty()) {
                std::string z;
                for (const auto& x : c.sizes) z += (z.empty() ? "" : "; ") + x;
                line("   Rule-of-thumb sizes (" + c.material + "): " + z);
            }
        }
    }
    line(conceptNote());
    return s;
}

json::Value resultJson(const Result& r)
{
    using json::Value;
    Value o = Value::object();
    o.set("concept_only", Value::string(conceptNote()));
    if (!r.ok) {
        o.set("error", Value::string(r.error));
        return o;
    }
    const Features& f = r.f;
    const double mpu = r.metersPerUnit;
    Value fe = Value::object();
    Value sh = Value::object();
    for (int i = 0; i < kCurvKinds; ++i) sh.set(curvKey(Curv(i)), Value::number(std::round(f.share[i] * 1000) / 1000));
    fe.set("curvature_share", sh);
    fe.set("area_m2", Value::number(f.area * mpu * mpu));
    fe.set("span_m", Value::number(f.span * mpu));
    fe.set("rise_m", Value::number(f.rise * mpu));
    fe.set("rise_span", Value::number(f.riseSpan));
    fe.set("cantilever_m", Value::number(f.cantilever * mpu));
    fe.set("cantilever_ratio", Value::number(f.cantileverRatio));
    fe.set("height_m", Value::number(f.height * mpu));
    fe.set("span", Value::number(f.span));
    fe.set("rise", Value::number(f.rise));
    fe.set("cantilever", Value::number(f.cantilever));
    fe.set("support", Value::string(supportKey(f.support)));
    fe.set("support_count", Value::number(f.supportCount));
    fe.set("support_spacing_m", Value::number(f.supportSpacing * mpu));
    fe.set("supports_given", Value::boolean(f.supportsGiven));
    fe.set("ground_z", Value::number(f.groundZ));
    fe.set("on_terrain", Value::boolean(f.onTerrain));
    fe.set("opening_share", Value::number(f.openingShare));
    fe.set("openings", Value::number(double(r.openings.size())));
    fe.set("central_opening", Value::boolean(f.centralOpening));
    fe.set("use", Value::string(f.use == Use::Floors ? "floors" : f.use == Use::Roof ? "roof" : "unknown"));
    fe.set("open", Value::boolean(f.open));
    fe.set("self_intersecting", Value::boolean(f.selfIntersecting));
    fe.set("fragmented", Value::boolean(f.fragmented));
    fe.set("pieces", Value::number(f.pieces));
    o.set("features", fe);
    Value cs = Value::array();
    for (size_t i : r.shown) {
        const Candidate& c = r.ranked[i];
        Value x = Value::object();
        x.set("id", Value::string(c.system->id));
        x.set("name", Value::string(c.system->name));
        x.set("name_zh", Value::string(c.system->nameZh));
        x.set("score", Value::number(std::round(c.score)));
        if (c.added) x.set("added", Value::boolean(true));
        auto list = [](const std::vector<std::string>& v) {
            Value a = Value::array();
            for (const auto& s : v) a.push(Value::string(s));
            return a;
        };
        x.set("reasons", list(c.reasons));
        x.set("reasons_zh", list(c.reasonsZh));
        x.set("risks", list(c.risks));
        x.set("risks_zh", list(c.risksZh));
        x.set("material", Value::string(c.material));
        x.set("sizes", list(c.sizes));
        x.set("sizes_zh", list(c.sizesZh));
        cs.push(x);
    }
    o.set("candidates", cs);
    Value ns = Value::array();
    for (const auto& n : r.notes) ns.push(Value::string(n));
    o.set("notes", ns);
    o.set("need_supports", Value::boolean(r.needSupports));
    return o;
}

}  // namespace dn::structure

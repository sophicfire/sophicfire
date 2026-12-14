// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): projected proportions of a view, and a photo's camera
// from its vanishing points.
#include "core/ViewProportions.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>

#include "core/Document.h"
#include "core/ImageSilhouette.h"
#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/ViewImages.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kGrid = 256;  // cells along the whole's longer side

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

std::string fmt(double v, int digits = 3)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    return b;
}

// Points and triangles of what an object shows (its display mesh), or points along a curve, or its point.
struct Shape {
    std::vector<ON_3dPoint> points;
    std::vector<std::array<int, 3>> triangles;
};

void addMesh(Shape& s, const ON_Mesh& m)
{
    const int base = int(s.points.size());
    for (int i = 0; i < m.VertexCount(); ++i) s.points.push_back(m.Vertex(i));
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        s.triangles.push_back({base + f.vi[0], base + f.vi[1], base + f.vi[2]});
        if (f.vi[2] != f.vi[3]) s.triangles.push_back({base + f.vi[0], base + f.vi[2], base + f.vi[3]});
    }
}

void addDisplay(Shape& s, const DisplayMesh& m)
{
    const int base = int(s.points.size());
    s.points.insert(s.points.end(), m.vertices.begin(), m.vertices.end());
    for (const auto& f : m.faces) {
        s.triangles.push_back({base + f[0], base + f[1], base + f[2]});
        if (f[2] != f[3]) s.triangles.push_back({base + f[0], base + f[2], base + f[3]});
    }
}

Shape shapeOf(const Object& o)
{
    Shape s;
    if (!o.geometry) return s;
    const ON_Geometry& g = *o.geometry;
    if (const auto* c = ON_Curve::Cast(&g)) {
        const ON_Interval d = c->Domain();
        for (int i = 0; i <= 200; ++i) s.points.push_back(c->PointAt(d.ParameterAt(i / 200.0)));
        return s;
    }
    if (const auto* p = ON_Point::Cast(&g)) {
        s.points.push_back(p->point);
        return s;
    }
    if (ON_Brep::Cast(&g) || ON_Mesh::Cast(&g) || ON_SubD::Cast(&g)) {
        if (const auto m = objectDisplayMesh(o); m && !m->vertices.empty()) {
            addDisplay(s, *m);
            return s;
        }
    }
    if (ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(g.BrepForm());
        if (b) {
            const DisplayMesh m = meshBrep(*b, displaySettings(*b));
            if (!m.vertices.empty()) {
                addDisplay(s, m);
                return s;
            }
        }
    }
    // Anything else: its box.
    ON_BoundingBox box = g.BoundingBox();
    if (!box.IsValid()) return s;
    ON_3dPoint c[8];
    box.GetCorners(c);
    s.points.assign(c, c + 8);
    static const int quads[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    for (const auto& q : quads) {
        s.triangles.push_back({q[0], q[1], q[2]});
        s.triangles.push_back({q[0], q[2], q[3]});
    }
    return s;
}

bool hasFaces(const ON_Geometry& g)
{
    return ON_Brep::Cast(&g) || ON_Mesh::Cast(&g) || ON_SubD::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g);
}

// A grid of cells over the whole's box.
struct Grid {
    double x0 = 0, y0 = 0, cell = 1;
    int w = 1, h = 1;
    std::vector<unsigned char> mask(bool on = false) const { return std::vector<unsigned char>(size_t(w) * size_t(h), on ? 1 : 0); }
    int col(double x) const { return std::clamp(int(std::floor((x - x0) / cell)), 0, w - 1); }
    int row(double y) const { return std::clamp(int(std::floor((y - y0) / cell)), 0, h - 1); }
};

void fillTriangle(const Grid& g, std::vector<unsigned char>& m, const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c)
{
    // The cells whose centres are inside, and the corners' own cells (a thin triangle still shows).
    for (const ON_2dPoint* p : {&a, &b, &c}) m[size_t(g.row(p->y)) * size_t(g.w) + size_t(g.col(p->x))] = 1;
    const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::fabs(area) < 1e-12) return;
    const int c0 = g.col(std::min({a.x, b.x, c.x})), c1 = g.col(std::max({a.x, b.x, c.x}));
    const int r0 = g.row(std::min({a.y, b.y, c.y})), r1 = g.row(std::max({a.y, b.y, c.y}));
    auto edge = [](const ON_2dPoint& p, const ON_2dPoint& q, double x, double y) { return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x); };
    for (int r = r0; r <= r1; ++r) {
        const double y = g.y0 + (r + 0.5) * g.cell;
        for (int col = c0; col <= c1; ++col) {
            const double x = g.x0 + (col + 0.5) * g.cell;
            const double e0 = edge(a, b, x, y), e1 = edge(b, c, x, y), e2 = edge(c, a, x, y);
            const bool in = area > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0) : (e0 <= 0 && e1 <= 0 && e2 <= 0);
            if (in) m[size_t(r) * size_t(g.w) + size_t(col)] = 1;
        }
    }
}

// Distance (cells) from each cell to the nearest set cell of `m` (two-pass chamfer, 1 and sqrt 2).
std::vector<float> distanceField(const Grid& g, const std::vector<unsigned char>& m)
{
    const float big = 1e9f, d1 = 1.0f, d2 = 1.41421356f;
    std::vector<float> d(m.size(), big);
    for (size_t i = 0; i < m.size(); ++i)
        if (m[i]) d[i] = 0;
    auto at = [&](int r, int c) -> float& { return d[size_t(r) * size_t(g.w) + size_t(c)]; };
    for (int r = 0; r < g.h; ++r)
        for (int c = 0; c < g.w; ++c) {
            float& v = at(r, c);
            if (c > 0) v = std::min(v, at(r, c - 1) + d1);
            if (r > 0) {
                v = std::min(v, at(r - 1, c) + d1);
                if (c > 0) v = std::min(v, at(r - 1, c - 1) + d2);
                if (c + 1 < g.w) v = std::min(v, at(r - 1, c + 1) + d2);
            }
        }
    for (int r = g.h - 1; r >= 0; --r)
        for (int c = g.w - 1; c >= 0; --c) {
            float& v = at(r, c);
            if (c + 1 < g.w) v = std::min(v, at(r, c + 1) + d1);
            if (r + 1 < g.h) {
                v = std::min(v, at(r + 1, c) + d1);
                if (c + 1 < g.w) v = std::min(v, at(r + 1, c + 1) + d2);
                if (c > 0) v = std::min(v, at(r + 1, c - 1) + d2);
            }
        }
    return d;
}

const ProjectedPart* partNamed(const ViewProportions& v, const std::string& label, size_t* index = nullptr)
{
    const std::string l = lower(trim(label));
    if (l == "whole" || l == "all") return &v.whole;
    for (size_t i = 0; i < v.parts.size(); ++i)
        if (lower(v.parts[i].label) == l) {
            if (index) *index = i;
            return &v.parts[i];
        }
    return nullptr;
}

std::optional<double> term(const ViewProportions& v, const std::string& t0, std::string* why)
{
    const std::string t = trim(t0);
    if (lower(t) == "symmetry") return v.symmetry;
    if (lower(t).rfind("gap(", 0) == 0 && t.back() == ')') {
        const std::string inner = t.substr(4, t.size() - 5);
        const auto comma = inner.find(',');
        if (comma == std::string::npos) {
            if (why) *why = "gap(a,b) names two parts";
            return std::nullopt;
        }
        size_t a = 0, b = 0;
        const std::string an = trim(inner.substr(0, comma)), bn = trim(inner.substr(comma + 1));
        const ProjectedPart* pa = partNamed(v, an, &a);
        const ProjectedPart* pb = partNamed(v, bn, &b);
        if (!pa || !pb || pa == &v.whole || pb == &v.whole) {
            if (why) *why = "gap(" + an + "," + bn + "): no such parts";
            return std::nullopt;
        }
        for (const auto& g : v.gaps)
            if ((g.a == a && g.b == b) || (g.a == b && g.b == a)) return g.pixels;
        if (why) *why = "gap(" + an + "," + bn + "): not measured";
        return std::nullopt;
    }
    const auto dot = t.rfind('.');
    if (dot == std::string::npos) {
        if (why) *why = "'" + t + "' is not part.w, part.h ... (or gap(a,b), symmetry)";
        return std::nullopt;
    }
    const ProjectedPart* p = partNamed(v, t.substr(0, dot));
    if (!p) {
        if (why) *why = "no part '" + trim(t.substr(0, dot)) + "' (parts: whole";
        if (why)
            for (const auto& q : v.parts) *why += ", " + q.label;
        if (why) *why += ")";
        return std::nullopt;
    }
    if (!p->shown) {
        if (why) *why = "'" + p->label + "' is not in front of the camera";
        return std::nullopt;
    }
    const std::string k = lower(trim(t.substr(dot + 1)));
    if (k == "w" || k == "width") return p->width();
    if (k == "h" || k == "height") return p->height();
    if (k == "cx") return (p->left + p->right) / 2 - v.whole.left;
    if (k == "cy") return (p->top + p->bottom) / 2 - v.whole.top;
    if (k == "left") return p->left - v.whole.left;
    if (k == "right") return p->right - v.whole.left;
    if (k == "top") return p->top - v.whole.top;
    if (k == "bottom") return p->bottom - v.whole.top;
    if (k == "area") return p->area;
    if (why) *why = "'" + k + "' is none of w, h, cx, cy, left, right, top, bottom, area";
    return std::nullopt;
}

}  // namespace

std::vector<ProportionPartSpec> defaultProportionParts(const Document& doc, bool curves)
{
    std::vector<ProportionPartSpec> out;
    std::map<std::string, size_t> byName;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o) || ON_UuidIsNotNil(o.space)) continue;
        if (!picturePath(*o.geometry).empty()) continue;
        if (!hasFaces(*o.geometry) && !(curves && ON_Curve::Cast(o.geometry.get()))) continue;
        if (!o.name.empty()) {
            const auto it = byName.find(o.name);
            if (it != byName.end()) {
                out[it->second].ids.push_back(o.id);
                continue;
            }
            byName[o.name] = out.size();
            out.push_back({o.name, {o.id}});
        } else {
            out.push_back({"#" + std::to_string(o.id), {o.id}});
        }
    }
    return out;
}

ViewProportions measureViewProportions(const Document& doc, const Projector& project, double viewWidth, double viewHeight,
                                       const std::vector<ProportionPartSpec>& parts)
{
    ViewProportions v;
    v.viewWidth = viewWidth, v.viewHeight = viewHeight;
    struct Projected {
        std::vector<ON_2dPoint> points;  // NaN: behind the camera
        std::vector<std::array<int, 3>> triangles;
    };
    std::vector<std::vector<Projected>> shapes(parts.size());
    const double inf = std::numeric_limits<double>::infinity();
    double x0 = inf, y0 = inf, x1 = -inf, y1 = -inf;
    for (size_t i = 0; i < parts.size(); ++i) {
        ProjectedPart p;
        p.label = parts[i].label;
        p.ids = parts[i].ids;
        p.left = p.top = inf;
        p.right = p.bottom = -inf;
        for (ObjectId id : parts[i].ids) {
            const Object* o = doc.find(id);
            if (!o) continue;
            const Shape s = shapeOf(*o);
            Projected pr;
            pr.triangles = s.triangles;
            pr.points.reserve(s.points.size());
            for (const ON_3dPoint& w : s.points) {
                const ON_2dPoint q = project(w);
                pr.points.push_back(q);
                if (!std::isfinite(q.x) || !std::isfinite(q.y)) continue;
                p.shown = true;
                p.left = std::min(p.left, q.x), p.right = std::max(p.right, q.x);
                p.top = std::min(p.top, q.y), p.bottom = std::max(p.bottom, q.y);
            }
            shapes[i].push_back(std::move(pr));
        }
        if (p.shown) {
            x0 = std::min(x0, p.left), x1 = std::max(x1, p.right);
            y0 = std::min(y0, p.top), y1 = std::max(y1, p.bottom);
        } else {
            p.left = p.top = p.right = p.bottom = 0;
        }
        v.parts.push_back(std::move(p));
    }
    v.whole.label = "whole";
    if (!(x1 >= x0) || !(y1 >= y0)) return v;
    v.whole.shown = true;
    v.whole.left = x0, v.whole.right = x1, v.whole.top = y0, v.whole.bottom = y1;
    for (const auto& p : v.parts) v.whole.ids.insert(v.whole.ids.end(), p.ids.begin(), p.ids.end());

    // The silhouettes, drawn on a grid over the whole's box.
    Grid g;
    g.cell = std::max({x1 - x0, y1 - y0, 1e-9}) / kGrid;
    g.x0 = x0, g.y0 = y0;
    g.w = std::max(1, int(std::ceil((x1 - x0) / g.cell)) + (x1 - x0 < g.cell ? 1 : 0));
    g.h = std::max(1, int(std::ceil((y1 - y0) / g.cell)) + (y1 - y0 < g.cell ? 1 : 0));
    g.w = std::min(g.w, kGrid + 1), g.h = std::min(g.h, kGrid + 1);
    v.cell = g.cell;
    std::vector<std::vector<unsigned char>> masks;
    std::vector<unsigned char> all = g.mask();
    for (size_t i = 0; i < parts.size(); ++i) {
        std::vector<unsigned char> m = g.mask();
        for (const Projected& pr : shapes[i]) {
            auto ok = [&](int k) { return k >= 0 && size_t(k) < pr.points.size() && std::isfinite(pr.points[size_t(k)].x) && std::isfinite(pr.points[size_t(k)].y); };
            if (pr.triangles.empty()) {  // a curve or a point: its points
                for (const ON_2dPoint& q : pr.points)
                    if (std::isfinite(q.x) && std::isfinite(q.y)) m[size_t(g.row(q.y)) * size_t(g.w) + size_t(g.col(q.x))] = 1;
                continue;
            }
            for (const auto& t : pr.triangles)
                if (ok(t[0]) && ok(t[1]) && ok(t[2])) fillTriangle(g, m, pr.points[size_t(t[0])], pr.points[size_t(t[1])], pr.points[size_t(t[2])]);
        }
        size_t n = 0;
        for (size_t k = 0; k < m.size(); ++k) {
            n += m[k];
            all[k] |= m[k];
        }
        v.parts[i].area = double(n) * g.cell * g.cell;
        masks.push_back(std::move(m));
    }
    size_t total = 0;
    for (unsigned char c : all) total += c;
    v.whole.area = double(total) * g.cell * g.cell;

    // Symmetry about the whole's vertical middle.
    {
        const double mid = (x0 + x1) / 2;
        size_t both = 0, either = 0;
        int worstRow = 0;
        size_t worst = 0;
        for (int r = 0; r < g.h; ++r) {
            size_t off = 0;
            for (int c = 0; c < g.w; ++c) {
                const double x = g.x0 + (c + 0.5) * g.cell;
                const int mc = g.col(2 * mid - x);
                const bool a = all[size_t(r) * size_t(g.w) + size_t(c)] != 0, b = all[size_t(r) * size_t(g.w) + size_t(mc)] != 0;
                both += a && b;
                either += a || b;
                off += a != b;
            }
            if (off > worst) worst = off, worstRow = r;
        }
        v.symmetry = either ? double(both) / double(either) : 1.0;
        v.symmetryWorst = y1 > y0 ? std::clamp((g.y0 + (worstRow + 0.5) * g.cell - y0) / (y1 - y0), 0.0, 1.0) : 0;
    }

    // Gaps between parts (at most 16 parts).
    if (parts.size() >= 2 && parts.size() <= 16) {
        std::vector<std::vector<float>> fields;
        for (const auto& m : masks) fields.push_back(distanceField(g, m));
        for (size_t a = 0; a < parts.size(); ++a)
            for (size_t b = a + 1; b < parts.size(); ++b) {
                if (!v.parts[a].shown || !v.parts[b].shown) continue;
                ViewProportions::Gap gap;
                gap.a = a, gap.b = b;
                float nearest = 1e9f;
                for (size_t k = 0; k < masks[b].size(); ++k)
                    if (masks[b][k]) nearest = std::min(nearest, fields[a][k]);
                gap.overlap = nearest == 0;
                gap.pixels = std::max(0.0, double(nearest) - 1.0) * g.cell;  // neighbouring cells: touching
                v.gaps.push_back(gap);
            }
    }
    return v;
}

std::optional<double> viewRatio(const ViewProportions& v, const std::string& expr, std::string* why)
{
    const std::string e = trim(expr);
    if (lower(e) == "symmetry") return v.symmetry;
    // The division sign outside gap( ).
    int depth = 0;
    size_t slash = std::string::npos;
    for (size_t i = 0; i < e.size(); ++i) {
        if (e[i] == '(') ++depth;
        else if (e[i] == ')') --depth;
        else if (e[i] == '/' && depth == 0) slash = i;
    }
    if (slash == std::string::npos) {
        if (why) *why = "a ratio is A/B (\"body.h/whole.h\"), or symmetry";
        return std::nullopt;
    }
    const auto a = term(v, e.substr(0, slash), why);
    if (!a) return std::nullopt;
    const auto b = term(v, e.substr(slash + 1), why);
    if (!b) return std::nullopt;
    if (std::fabs(*b) < 1e-12) {
        if (why) *why = "'" + trim(e.substr(slash + 1)) + "' is 0";
        return std::nullopt;
    }
    return *a / *b;
}

std::vector<RatioCompare> compareViewRatios(const ViewProportions& v, const std::vector<std::pair<std::string, double>>& wanted, double tol)
{
    std::vector<RatioCompare> out;
    for (const auto& [expr, want] : wanted) {
        RatioCompare c;
        c.expr = expr;
        c.want = want;
        std::string why;
        if (const auto got = viewRatio(v, expr, &why)) {
            c.got = *got;
            c.off = std::fabs(want) > 1e-12 ? (*got - want) / std::fabs(want) : *got;
            c.ok = std::fabs(c.off) <= tol + 1e-12;
        } else {
            c.error = why;
        }
        out.push_back(std::move(c));
    }
    return out;
}

std::string viewProportionsText(const ViewProportions& v, const std::vector<RatioCompare>& compared, const std::string& view, double unitsPerPixel)
{
    std::string s = "view_proportions of " + view + " (" + fmt(v.viewWidth, 0) + " x " + fmt(v.viewHeight, 0) + " px";
    if (unitsPerPixel > 0) s += "; 1 px = " + fmt(unitsPerPixel, 4) + " model units on the view plane";
    s += ")\n";
    if (!v.whole.shown) return s + "Nothing measured is in front of the camera (parts: " + std::to_string(v.parts.size()) + ").\n";
    const ProjectedPart& w = v.whole;
    const double H = std::max(w.height(), 1e-9), W = std::max(w.width(), 1e-9);
    s += "whole: " + std::to_string(v.parts.size()) + " part" + (v.parts.size() == 1 ? "" : "s") + ", " + fmt(W, 0) + " x " + fmt(H, 0) +
         " px, w/h " + fmt(W / H) + "; in the view x " + fmt(w.left / std::max(v.viewWidth, 1.0), 2) + ".." +
         fmt(w.right / std::max(v.viewWidth, 1.0), 2) + ", y " + fmt(w.top / std::max(v.viewHeight, 1.0), 2) + ".." +
         fmt(w.bottom / std::max(v.viewHeight, 1.0), 2) + " (fractions from the top left); silhouette fills " +
         fmt(w.area / (W * H), 2) + " of its box\n";
    s += "parts (w, h: fractions of the whole's height; x, y: the part's box within the whole's, 0..1 from its left and top; "
         "area: share of the whole's silhouette):\n";
    for (const auto& p : v.parts) {
        s += "- " + p.label;
        if (p.ids.size() > 1 || p.label[0] != '#') {
            s += " (";
            for (size_t i = 0; i < p.ids.size(); ++i) s += (i ? ", #" : "#") + std::to_string(p.ids[i]);
            s += ")";
        }
        if (!p.shown) {
            s += ": not in front of the camera\n";
            continue;
        }
        s += ": w " + fmt(p.width() / H) + " h " + fmt(p.height() / H) + " w/h " + fmt(p.width() / std::max(p.height(), 1e-9)) + " x " +
             fmt((p.left - w.left) / W, 2) + ".." + fmt((p.right - w.left) / W, 2) + " y " + fmt((p.top - w.top) / H, 2) + ".." +
             fmt((p.bottom - w.top) / H, 2) + " area " + fmt(w.area > 0 ? p.area / w.area : 0, 2) + "\n";
    }
    if (!v.gaps.empty()) {
        s += "between parts, as the view shows them (gap: fraction of the whole's height; 3D contact: relations, check clearance):\n";
        for (const auto& g : v.gaps) {
            s += "- " + v.parts[g.a].label + " / " + v.parts[g.b].label + ": ";
            if (g.overlap) s += "overlapping in the view\n";
            else if (g.pixels <= 0) s += "touching\n";
            else s += "gap " + fmt(g.pixels / H) + "\n";
        }
    }
    s += "symmetry about the whole's vertical middle: " + fmt(v.symmetry, 2) + " of the silhouette matches its mirror image";
    if (v.symmetry < 0.995) s += " (most off at y " + fmt(v.symmetryWorst, 2) + ")";
    s += "\naccuracy: about " + fmt(v.cell / H, 3) + " of the whole's height\n";
    if (!compared.empty()) {
        int off = 0;
        for (const auto& c : compared) off += c.ok ? 0 : 1;
        s += "compare: " + std::to_string(compared.size() - size_t(off)) + " of " + std::to_string(compared.size()) + " within tolerance\n";
        for (const auto& c : compared) {
            if (!c.error.empty()) {
                s += "- " + c.expr + ": " + c.error + "\n";
                continue;
            }
            s += "- " + c.expr + ": want " + fmt(c.want) + ", got " + fmt(c.got);
            if (std::fabs(c.want) > 1e-12) s += " (" + std::string(c.off >= 0 ? "+" : "") + fmt(100 * c.off, 1) + "%)";
            s += c.ok ? " ok\n" : " OFF\n";
        }
        if (off) s += "Fix the relations and masses that are off before adding details.\n";
    }
    return s;
}

// Card 37D: the reference image's own read-out, from boxes.
ViewProportions imageProportions(const std::vector<ImagePartBox>& boxes)
{
    ViewProportions v;
    v.symmetry = 1, v.cell = 1;
    bool haveWhole = false;
    for (const ImagePartBox& b : boxes) {
        ProjectedPart p;
        p.label = b.label;
        p.shown = true;
        p.left = std::min(b.left, b.right), p.right = std::max(b.left, b.right);
        p.top = std::min(b.top, b.bottom), p.bottom = std::max(b.top, b.bottom);
        p.area = p.width() * p.height();
        const std::string l = lower(trim(b.label));
        if (l == "whole" || l == "all") {
            v.whole = p;
            v.whole.label = "whole";
            haveWhole = true;
            continue;
        }
        v.parts.push_back(std::move(p));
    }
    if (!haveWhole && !v.parts.empty()) {
        v.whole = v.parts.front();
        v.whole.label = "whole";
        for (const auto& p : v.parts) {
            v.whole.left = std::min(v.whole.left, p.left), v.whole.right = std::max(v.whole.right, p.right);
            v.whole.top = std::min(v.whole.top, p.top), v.whole.bottom = std::max(v.whole.bottom, p.bottom);
        }
        v.whole.area = v.whole.width() * v.whole.height();
    }
    v.viewWidth = v.whole.right, v.viewHeight = v.whole.bottom;
    for (size_t a = 0; a < v.parts.size(); ++a)
        for (size_t b = a + 1; b < v.parts.size(); ++b) {
            const ProjectedPart &pa = v.parts[a], &pb = v.parts[b];
            const double dx = std::max({0.0, pa.left - pb.right, pb.left - pa.right});
            const double dy = std::max({0.0, pa.top - pb.bottom, pb.top - pa.bottom});
            ViewProportions::Gap g;
            g.a = a, g.b = b;
            g.pixels = std::hypot(dx, dy);
            g.overlap = dx <= 0 && dy <= 0 && std::min(pa.right, pb.right) > std::max(pa.left, pb.left) && std::min(pa.bottom, pb.bottom) > std::max(pa.top, pb.top);
            v.gaps.push_back(g);
        }
    return v;
}

std::vector<std::string> sharedRatios(const ViewProportions& image, const ViewProportions& model)
{
    std::vector<std::string> out;
    if (!image.whole.shown) return out;
    out.push_back("whole.w/whole.h");
    for (const auto& p : image.parts) {
        if (!partNamed(model, p.label)) continue;
        for (const char* r : {".w/whole.h", ".h/whole.h", ".cx/whole.w", ".cy/whole.h"}) out.push_back(p.label + r);
    }
    return out;
}

// ---- Card 39B1: the silhouette along a line, and a section's box.
std::vector<SilhouetteSpan> silhouetteSpans(const Document& doc, const Projector& project, const std::vector<ObjectId>& ids,
                                            const ON_2dPoint& a, const ON_2dPoint& b)
{
    std::vector<SilhouetteSpan> spans;
    const double len = a.DistanceTo(b);
    if (!(len > 0)) return spans;
    const ON_2dVector u((b.x - a.x) / len, (b.y - a.y) / len), n(-u.y, u.x);
    auto along = [&](const ON_2dPoint& p) { return (p.x - a.x) * u.x + (p.y - a.y) * u.y; };
    auto across = [&](const ON_2dPoint& p) { return (p.x - a.x) * n.x + (p.y - a.y) * n.y; };
    auto finite = [](const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const Shape s = shapeOf(*o);
        std::vector<ON_2dPoint> q;
        q.reserve(s.points.size());
        for (const ON_3dPoint& w : s.points) q.push_back(project(w));
        if (s.triangles.empty()) {  // a curve: where its polyline crosses the line
            for (size_t i = 1; i < q.size(); ++i) {
                if (!finite(q[i - 1]) || !finite(q[i])) continue;
                const double d0 = across(q[i - 1]), d1 = across(q[i]);
                if ((d0 > 0) == (d1 > 0) && d0 != 0 && d1 != 0) continue;
                const double f = std::fabs(d0 - d1) > 1e-12 ? d0 / (d0 - d1) : 0;
                const double t = along(q[i - 1]) + f * (along(q[i]) - along(q[i - 1]));
                spans.push_back({t - 0.5, t + 0.5});
            }
            continue;
        }
        for (const auto& tri : s.triangles) {
            const ON_2dPoint* v[3] = {&q[size_t(tri[0])], &q[size_t(tri[1])], &q[size_t(tri[2])]};
            if (!finite(*v[0]) || !finite(*v[1]) || !finite(*v[2])) continue;
            const double d[3] = {across(*v[0]), across(*v[1]), across(*v[2])};
            if ((d[0] > 0 && d[1] > 0 && d[2] > 0) || (d[0] < 0 && d[1] < 0 && d[2] < 0)) continue;
            double lo = 1e300, hi = -1e300;
            for (int k = 0; k < 3; ++k) {
                const int m = (k + 1) % 3;
                if (d[k] == 0) lo = std::min(lo, along(*v[k])), hi = std::max(hi, along(*v[k]));
                if ((d[k] < 0 && d[m] > 0) || (d[k] > 0 && d[m] < 0)) {
                    const double f = d[k] / (d[k] - d[m]);
                    const double t = along(*v[k]) + f * (along(*v[m]) - along(*v[k]));
                    lo = std::min(lo, t), hi = std::max(hi, t);
                }
            }
            if (hi >= lo) spans.push_back({lo, hi});
        }
    }
    std::sort(spans.begin(), spans.end(), [](const SilhouetteSpan& x, const SilhouetteSpan& y) { return x.from < y.from; });
    std::vector<SilhouetteSpan> merged;
    for (const auto& sp : spans) {
        if (!merged.empty() && sp.from <= merged.back().to + 0.75) merged.back().to = std::max(merged.back().to, sp.to);
        else merged.push_back(sp);
    }
    return merged;
}

std::vector<unsigned char> silhouetteMask(const Document& doc, const std::function<ON_2dPoint(const ON_3dPoint&)>& toPixel,
                                          const std::vector<ObjectId>& ids, int w, int h)
{
    std::vector<unsigned char> m(size_t(std::max(0, w)) * size_t(std::max(0, h)), 0);
    if (m.empty()) return m;
    auto finite = [](const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const Shape s = shapeOf(*o);
        std::vector<ON_2dPoint> q;
        q.reserve(s.points.size());
        for (const ON_3dPoint& p : s.points) q.push_back(toPixel(p));
        if (s.triangles.empty()) {  // a curve or a point: its points
            for (const ON_2dPoint& p : q)
                if (finite(p)) fillMaskTriangle(m, w, h, p, p, p);
            continue;
        }
        for (const auto& t : s.triangles) {
            const ON_2dPoint &a = q[size_t(t[0])], &b = q[size_t(t[1])], &c = q[size_t(t[2])];
            if (finite(a) && finite(b) && finite(c)) fillMaskTriangle(m, w, h, a, b, c);
        }
    }
    return m;
}

std::vector<ON_3dPoint> sectionPoints(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane)
{
    std::vector<ON_3dPoint> pts;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const Shape s = shapeOf(*o);
        std::vector<double> d;
        d.reserve(s.points.size());
        for (const ON_3dPoint& p : s.points) d.push_back(plane.DistanceTo(p));
        auto cut = [&](int i, int j) {
            const double a = d[size_t(i)], b = d[size_t(j)];
            if (a == 0) pts.push_back(s.points[size_t(i)]);
            if ((a < 0 && b > 0) || (a > 0 && b < 0)) pts.push_back(s.points[size_t(i)] + (a / (a - b)) * (s.points[size_t(j)] - s.points[size_t(i)]));
        };
        if (s.triangles.empty()) {
            for (size_t i = 1; i < s.points.size(); ++i) cut(int(i - 1), int(i));
            continue;
        }
        for (const auto& t : s.triangles)
            for (int k = 0; k < 3; ++k) cut(t[size_t(k)], t[size_t((k + 1) % 3)]);
    }
    return pts;
}

std::optional<ON_BoundingBox> sectionBox(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane)
{
    const auto pts = sectionPoints(doc, ids, plane);
    if (pts.empty()) return std::nullopt;
    ON_BoundingBox box;
    for (const ON_3dPoint& p : pts) box.Set(p, box.IsValid() ? true : false);
    return box;
}

std::optional<double> tiltFromEllipse(double axisA, double axisB)
{
    if (!(axisA > 0) || !(axisB > 0)) return std::nullopt;
    const double major = std::max(axisA, axisB), minor = std::min(axisA, axisB);
    return std::asin(std::clamp(minor / major, 0.0, 1.0)) * 180 / kPi;
}

VanishingCamera cameraFromVanishingPoints(const ON_2dPoint& first, const ON_2dPoint& second, double imageWidth, double imageHeight, bool level,
                                          double viewWidth, double viewHeight, const ON_2dPoint* third, const ON_2dPoint* principal)
{
    VanishingCamera c;
    if (!(imageWidth > 0) || !(imageHeight > 0)) {
        c.why = "the image's size is needed";
        return c;
    }
    const double cx = imageWidth / 2, cy = imageHeight / 2;
    // DNURBS's lens: focal pixels = lens / 12 x half the view's shorter side, the photo fitted in the viewport.
    auto lensOf = [&](double focal) {
        const double vw = viewWidth > 0 ? viewWidth : imageWidth, vh = viewHeight > 0 ? viewHeight : imageHeight;
        const auto r = fittedRect(imageWidth, imageHeight, vw, vh);
        return 24.0 * focal * (r[2] / imageWidth) / std::min(vw, vh);
    };
    if (level && !third && !principal) {
        // Two-point perspective (verticals stay vertical): the camera looks level, the horizon's height is the lens shift.
        const double a = first.x - cx, b = second.x - cx;
        const double yh = (first.y + second.y) / 2;
        if (std::fabs(first.y - second.y) > 0.05 * imageHeight)
            c.why = "the two vanishing points are not level (" + fmt(std::fabs(first.y - second.y), 0) + " px apart): the photo is tilted; taken as level";
        const double f2 = -a * b;
        if (!(f2 > 0)) {
            c.why = "the vanishing points must lie on either side of the image's middle, far enough apart (one left, one right)";
            return c;
        }
        c.focal = std::sqrt(f2);
        c.yaw = std::atan(a / c.focal) * 180 / kPi;
        c.horizon = yh / imageHeight;
        c.principal = ON_2dPoint(cx, cy);
        c.look = ON_3dVector(std::cos(c.yaw * kPi / 180), std::sin(c.yaw * kPi / 180), 0);
        c.lens = lensOf(c.focal);
        c.ok = true;
        return c;
    }
    // Card 36B: the general camera (three-point perspective, a tilt, an off-centre principal point). The principal point:
    // given, else where the three vanishing points' altitudes cross (their orthocentre), else the image's middle.
    ON_2dPoint p(cx, cy);
    if (principal) {
        p = *principal;
        c.principalGiven = true;
    } else if (third) {
        // (H - v1).(v2 - v3) = 0 and (H - v2).(v1 - v3) = 0.
        const ON_2dVector e1 = second - *third, e2 = first - *third;
        const double det = e1.x * e2.y - e1.y * e2.x;
        if (std::fabs(det) < 1e-9 * imageWidth * imageHeight) {
            c.why = "the three vanishing points lie on one line: they give no camera";
            return c;
        }
        const double r1 = e1.x * first.x + e1.y * first.y, r2 = e2.x * second.x + e2.y * second.y;
        p = ON_2dPoint((r1 * e2.y - e1.y * r2) / det, (e1.x * r2 - r1 * e2.x) / det);
        c.principalEstimated = true;
    }
    c.principal = p;
    c.threePoint = third != nullptr;
    const double f2 = -((first.x - p.x) * (second.x - p.x) + (first.y - p.y) * (second.y - p.y));
    if (!(f2 > 0)) {
        c.why = third ? "the three vanishing points must make a triangle with all its angles under 90 degrees round the principal point "
                        "(the first two on either side of it, the third above or below)"
                      : "the vanishing points must lie on either side of the principal point, far enough apart (one left, one right)";
        return c;
    }
    const double f = std::sqrt(f2);
    c.focal = f;
    // Camera coordinates: x right, y down the image, z forward. The two horizontal directions (square to each other by
    // the focal length's choice) and the vertical one.
    ON_3dVector c1(first.x - p.x, first.y - p.y, f), c2(second.x - p.x, second.y - p.y, f);
    c1.Unitize();
    c2.Unitize();
    ON_3dVector up = ON_CrossProduct(c1, c2);
    if (up.y > 0) {  // the model's Z points up the image: the second direction is the other way along its line
        up = -up;
        c2 = -c2;
    }
    up.Unitize();
    if (third) {
        ON_3dVector c3(third->x - p.x, third->y - p.y, f);
        c3.Unitize();
        c.verticalCheck = std::acos(std::min(1.0, std::fabs(c3 * up))) * 180 / kPi;
    }
    // A camera vector in the model's (first, second, Z) frame.
    auto world = [&](const ON_3dVector& v) { return ON_3dVector(v * c1, v * c2, v * up); };
    const ON_3dVector axis = world(ON_3dVector(0, 0, 1));  // the principal ray
    c.yaw = std::atan2(axis.y, axis.x) * 180 / kPi;
    c.pitch = std::asin(std::clamp(-axis.z, -1.0, 1.0)) * 180 / kPi;
    // The viewport has no lens shift: its camera looks through the photo's middle (the fitted photo lines up there, the
    // rest within the principal point's offset to second order).
    ON_3dVector mid(cx - p.x, cy - p.y, f);
    mid.Unitize();
    c.look = world(mid);
    c.offCentre = std::acos(std::clamp(mid.z, -1.0, 1.0)) * 180 / kPi;
    // Its tilt as the viewport measures one: the photo's up, square to the line of sight, against the level up.
    ON_3dVector imgUp = world(ON_3dVector(0, -1, 0));
    imgUp = imgUp - (imgUp * c.look) * c.look;
    imgUp.Unitize();
    ON_3dVector right0 = ON_CrossProduct(c.look, ON_3dVector::ZAxis);
    if (right0.Unitize()) {
        const ON_3dVector up0 = ON_CrossProduct(right0, c.look);
        c.roll = std::atan2(-(imgUp * right0), imgUp * up0) * 180 / kPi;
        if (std::fabs(c.roll) < 1e-9) c.roll = 0;
    }
    // The horizon: the line through the two horizontal vanishing points, its height at the image's middle.
    const double dx = second.x - first.x;
    c.horizon = (std::fabs(dx) > 1e-12 ? first.y + (second.y - first.y) * (cx - first.x) / dx : 0.5 * (first.y + second.y)) / imageHeight;
    if (level && third) c.why = "level is ignored with a third (vertical) vanishing point: verticals then converge";
    c.lens = lensOf(f);
    c.ok = true;
    return c;
}

ON_3dVector vanishingViewDirection(const VanishingCamera& c, const ON_3dVector& firstAxis)
{
    ON_3dVector u(firstAxis.x, firstAxis.y, 0);
    if (!u.Unitize()) u = ON_3dVector(1, 0, 0);
    const ON_3dVector second(-u.y, u.x, 0);  // the first turned 90 degrees anticlockwise seen from above
    ON_3dVector d = c.look.x * u + c.look.y * second + c.look.z * ON_3dVector::ZAxis;
    if (!d.Unitize()) {
        const double t = c.yaw * kPi / 180, pt = c.pitch * kPi / 180;
        d = std::cos(pt) * (std::cos(t) * u + std::sin(t) * second) - std::sin(pt) * ON_3dVector::ZAxis;
    }
    return d;
}

}  // namespace dn

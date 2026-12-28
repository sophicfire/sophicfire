// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Writing .skp (docs/commands/skp.md): first the model as SketchUp's own kinds of thing (flat faces with holes, edges,
// definitions and where they are placed), then those to the file through OpenSKP, then the file read back and compared.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include <openskp/create.hpp>
#include <openskp/parser.hpp>
#include <openskp/triangulator.hpp>

#include "core/Annotation.h"
#include "core/AnnotationStyles.h"
#include "core/Blocks.h"
#include "core/Dimension.h"
#include "core/MaterialLibrary.h"
#include "core/SceneExport.h"
#include "core/SketchModel.h"
#include "core/Skp.h"

namespace dn {

ON_Xform skpPlacement(const std::vector<double>& m, double scale);  // Skp.cpp

namespace {

namespace sk = openskp;
using P = sk::Point3;

constexpr double kWeld = 0.001;  // inches: SketchUp takes points this near for one
constexpr double kFlat = 0.0004;  // a face's points this near its plane: flat (OpenSKP takes 0.0005)
constexpr int kSoft = 1, kSmooth = 2, kHidden = 4;

struct FaceOut {
    std::vector<P> outer;
    std::vector<std::vector<P>> holes;
    int material = -1, layer = -1;
    std::map<std::pair<P, P>, int> flags;               // soft, smooth, hidden by its sides
    std::vector<std::array<P, 3>> triangles;            // the same area in triangles, should the face not be flat enough
};
struct LineOut {
    std::vector<P> points;
    bool closed = false;
    int layer = -1, flags = 0;
};
struct InstanceOut {
    int def = -1;
    ON_Xform xf = ON_Xform::IdentityTransformation;  // translation in inches
    std::string name;
    int material = -1, layer = -1;
    bool hidden = false;
};
struct DimOut {
    P a, b, offset;    // the points measured, and from them to the dimension line
    std::string text;  // empty: SketchUp measures and writes it itself
    int layer = -1;
};
struct TextOut {
    std::string text;
    P at;                      // what it is on; the words stand at its end when it has a leader
    std::optional<P> leader;
    int layer = -1;
};
struct Content {
    std::vector<FaceOut> faces;
    std::vector<LineOut> lines;
    std::vector<InstanceOut> instances;
    std::vector<DimOut> dims;
    std::vector<TextOut> texts;
    bool empty() const { return faces.empty() && lines.empty() && instances.empty() && dims.empty() && texts.empty(); }
};
struct DefOut {
    std::string name, description;
    bool group = false;
    Content in;
};

std::pair<P, P> side(const P& a, const P& b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); }

struct Tally {
    long long faces = 0;
    ON_BoundingBox box;
};
void grow(ON_BoundingBox& to, const ON_BoundingBox& from, const ON_Xform& xf)
{
    if (!from.IsValid()) return;
    ON_BoundingBox b = from;
    b.Transform(xf);
    to.Union(b);
}

struct Writer {
    const Document& doc;
    int quality;
    SkpReport& rep;
    double scale;  // the model's units to inches
    std::vector<DefOut> defs;  // one used by another comes before it
    Content root;
    std::map<ON_UUID, int, bool (*)(const ON_UUID&, const ON_UUID&)> blockDef{
        [](const ON_UUID& a, const ON_UUID& b) { return ON_UuidCompare(a, b) < 0; }};
    struct Material {
        std::string name;
        ON_Color colour;
        double opacity = 1;
    };
    std::vector<Material> materials;
    std::map<std::string, int> materialOf;
    std::set<std::string> materialNames;
    std::map<int, int> layerOf;  // the model's layer -> `layers`
    std::vector<int> layers;
    std::map<const ON_Geometry*, Content> shapes;  // the same geometry in several colours is worked out once

    P at(const ON_3dPoint& p) const { return {p.x * scale, p.y * scale, p.z * scale}; }

    int tag(int layer)
    {
        if (layer < 0 || layer >= int(doc.layers().size())) return -1;
        const std::string& n = doc.layers()[size_t(layer)].name;
        if (n == "Default" || n == "Layer0" || n == "Untagged") return -1;
        auto [it, fresh] = layerOf.emplace(layer, int(layers.size()));
        if (fresh) layers.push_back(layer);
        return it->second;
    }

    int material(const ON_Color& c, const std::vector<std::pair<std::string, std::string>>* values)
    {
        if (c == ON_Color::UnsetColor) return -1;
        double opacity = 1 - c.FractionAlpha();
        std::string name;
        if (values) {
            for (const auto& [k, v] : *values) {
                if (k == matlib::kOpacity) opacity = std::clamp(std::atof(v.c_str()), 0.0, 1.0);
                if (k == matlib::kName) name = v;
            }
        }
        // The light grey unpainted faces come in with (Skp.cpp) goes back as unpainted.
        if (name.empty() && opacity >= 1 && c.Red() == 228 && c.Green() == 228 && c.Blue() == 224) return -1;
        char hex[16];
        std::snprintf(hex, sizeof hex, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
        char key[48];
        std::snprintf(key, sizeof key, "%s %.3f ", hex, opacity);
        auto [it, fresh] = materialOf.emplace(key + name, int(materials.size()));
        if (!fresh) return it->second;
        const std::string base = name.empty() ? std::string("Color ") + hex : name;
        std::string unique = base;
        for (int k = 2; !materialNames.insert(unique).second; ++k) unique = base + " " + std::to_string(k);
        materials.push_back({unique, c, opacity});
        return it->second;
    }

    // ---- shapes
    static void sides(FaceOut& f, const std::vector<P>& loop, const std::function<int(size_t)>& flagsOf)
    {
        for (size_t i = 0; i < loop.size(); ++i)
            if (const int fl = flagsOf(i)) f.flags[side(loop[i], loop[(i + 1) % loop.size()])] |= fl;
    }

    // A Sketch object: its faces and edges as they are.
    bool sketch(const ON_Geometry& g, Content& out)
    {
        SketchModel m(doc.absoluteTolerance());
        if (!m.fromGeometry(g)) return false;
        const auto& edges = m.edges();
        std::map<std::pair<int, int>, int> between;
        for (size_t i = 0; i < edges.size(); ++i)
            if (edges[i].alive) between[std::minmax(edges[i].v[0], edges[i].v[1])] = int(i);
        auto flags = [&](int e) { return (edges[size_t(e)].soft ? kSoft | kSmooth : 0) | (edges[size_t(e)].hidden ? kHidden : 0); };
        std::set<int> onFace;
        for (size_t f = 0; f < m.faces().size(); ++f) {
            if (!m.faces()[f].alive) continue;
            FaceOut o;
            const auto loops = m.faceLoops(int(f));
            std::vector<std::vector<int>> kept;
            for (size_t l = 0; l < loops.size(); ++l) {
                std::vector<P> pts;
                for (int v : loops[l]) pts.push_back(at(m.point(v)));
                sides(o, pts, [&](size_t i) {
                    auto it = between.find(std::minmax(loops[l][i], loops[l][(i + 1) % loops[l].size()]));
                    if (it == between.end()) return 0;
                    onFace.insert(it->second);
                    return flags(it->second);
                });
                (l == 0 ? o.outer : o.holes.emplace_back()) = std::move(pts);
            }
            if (o.outer.size() < 3) continue;
            // Its front stays its front (the loop runs counter-clockwise seen from it).
            if (const ON_3dVector n = newell(o.outer); n * m.faces()[f].normal < 0) std::reverse(o.outer.begin(), o.outer.end());
            o.material = material(m.faces()[f].color, nullptr);
            out.faces.push_back(std::move(o));
        }
        for (size_t e = 0; e < edges.size(); ++e)
            if (edges[e].alive && !onFace.count(int(e)))
                out.lines.push_back({{at(m.point(edges[e].v[0])), at(m.point(edges[e].v[1]))}, false, -1, flags(int(e))});
        return !out.empty();
    }

    static ON_3dVector newell(const std::vector<P>& l)
    {
        ON_3dVector n(0, 0, 0);
        for (size_t i = 1; i + 1 < l.size(); ++i)
            n += ON_CrossProduct(ON_3dVector(l[i][0] - l[0][0], l[i][1] - l[0][1], l[i][2] - l[0][2]),
                                 ON_3dVector(l[i + 1][0] - l[0][0], l[i + 1][1] - l[0][1], l[i + 1][2] - l[0][2]));
        return n;
    }

    // Anything with a mesh: its flat areas as whole faces, the curved ones as small faces with softened edges between.
    bool meshed(const ON_Mesh& m, Content& out)
    {
        // Points within SketchUp's tolerance are one.
        std::vector<P> pts;
        std::vector<int> to(size_t(m.VertexCount()));
        std::map<std::array<long long, 3>, std::vector<int>> grid;
        for (int i = 0; i < m.VertexCount(); ++i) {
            const P p = at(m.Vertex(i));
            const std::array<long long, 3> c{(long long)std::floor(p[0] / kWeld), (long long)std::floor(p[1] / kWeld), (long long)std::floor(p[2] / kWeld)};
            int found = -1;
            for (int d = 0; d < 27 && found < 0; ++d) {
                auto it = grid.find({c[0] + d % 3 - 1, c[1] + d / 3 % 3 - 1, c[2] + d / 9 - 1});
                if (it == grid.end()) continue;
                for (int k : it->second)
                    if (std::hypot(pts[size_t(k)][0] - p[0], pts[size_t(k)][1] - p[1], pts[size_t(k)][2] - p[2]) < kWeld) {
                        found = k;
                        break;
                    }
            }
            if (found < 0) {
                found = int(pts.size());
                pts.push_back(p);
                grid[c].push_back(found);
            }
            to[size_t(i)] = found;
        }
        struct Tri {
            int v[3], raw[3];
            ON_3dVector n;
            double area = 0, height = 0;
            int region = -1;
        };
        std::vector<Tri> tris;
        auto vec = [&](int a, int b) { return ON_3dVector(pts[size_t(b)][0] - pts[size_t(a)][0], pts[size_t(b)][1] - pts[size_t(a)][1], pts[size_t(b)][2] - pts[size_t(a)][2]); };
        auto add = [&](int a, int b, int c) {
            Tri t{{to[size_t(a)], to[size_t(b)], to[size_t(c)]}, {a, b, c}, {}, 0, 0, -1};
            if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[0] == t.v[2]) return;
            t.n = ON_CrossProduct(vec(t.v[0], t.v[1]), vec(t.v[0], t.v[2]));
            t.area = t.n.Length();
            t.height = t.area / std::max({vec(t.v[0], t.v[1]).Length(), vec(t.v[1], t.v[2]).Length(), vec(t.v[0], t.v[2]).Length()});
            // One with no area stays: it joins the triangles on its long side to the points along it.
            if (!t.n.Unitize() || t.height < 1e-5) t.n = ON_3dVector::ZeroVector;
            tris.push_back(t);
        };
        for (int i = 0; i < m.FaceCount(); ++i) {
            const ON_MeshFace& q = m.m_F[i];
            if (!q.IsQuad()) {
                add(q.vi[0], q.vi[1], q.vi[2]);
                continue;
            }
            // A quad split on its shorter diagonal.
            const ON_3dPoint a = m.Vertex(q.vi[0]), b = m.Vertex(q.vi[1]), c = m.Vertex(q.vi[2]), d = m.Vertex(q.vi[3]);
            if (a.DistanceTo(c) <= b.DistanceTo(d)) add(q.vi[0], q.vi[1], q.vi[2]), add(q.vi[0], q.vi[2], q.vi[3]);
            else add(q.vi[0], q.vi[1], q.vi[3]), add(q.vi[1], q.vi[2], q.vi[3]);
        }
        if (tris.empty()) return false;
        std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> edge;  // side -> (triangle, its side)
        for (size_t t = 0; t < tris.size(); ++t)
            for (int k = 0; k < 3; ++k) edge[std::minmax(tris[t].v[k], tris[t].v[(k + 1) % 3])].push_back({int(t), k});
        // Flat areas: grown from a triangle over the sides two triangles share, while they stay in its plane.
        std::vector<std::vector<int>> regions;
        std::vector<int> order(tris.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        // From the largest: its plane is the surest. A sliver's own direction says little, so only its points count.
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return tris[size_t(a)].area > tris[size_t(b)].area; });
        for (int seed : order) {
            if (tris[size_t(seed)].region >= 0) continue;
            const int r = int(regions.size());
            regions.emplace_back();
            std::vector<int> todo{seed};
            tris[size_t(seed)].region = r;
            const ON_3dVector n = tris[size_t(seed)].n;
            const int o = tris[size_t(seed)].v[0];
            while (!todo.empty()) {
                const int t = todo.back();
                todo.pop_back();
                regions[size_t(r)].push_back(t);
                for (int k = 0; k < 3; ++k) {
                    const auto& on = edge[std::minmax(tris[size_t(t)].v[k], tris[size_t(t)].v[(k + 1) % 3])];
                    if (on.size() != 2) continue;
                    const int w = on[0].first == t ? on[1].first : on[0].first;
                    Tri& u = tris[size_t(w)];
                    if (u.region >= 0 || (u.height > 0.002 && u.n * n < (u.height < 0.05 ? 0.5 : 0.99999))) continue;  // 0.26 degrees
                    bool flat = true;
                    for (int v : u.v) flat = flat && std::abs(vec(o, v) * n) < kFlat;
                    if (!flat) continue;
                    u.region = r;
                    todo.push_back(w);
                }
            }
        }
        // A side of the areas is soft where the surface goes on smoothly over it: the mesh shares its points there, or
        // the shading normals agree, and the turn is small.
        std::map<std::pair<int, int>, int> flags;
        std::unordered_map<int, std::set<int>> borders;  // point -> points it has a border side to
        for (const auto& [e, on] : edge) {
            if (on.size() == 2 && tris[size_t(on[0].first)].region == tris[size_t(on[1].first)].region) continue;
            borders[e.first].insert(e.second);
            borders[e.second].insert(e.first);
            if (on.size() != 2) continue;
            const Tri &a = tris[size_t(on[0].first)], &b = tris[size_t(on[1].first)];
            if (a.n * b.n < 0.76) continue;  // 40 degrees
            bool smooth = true;
            for (int v : {e.first, e.second}) {
                int ra = -1, rb = -1;
                for (int k = 0; k < 3; ++k) {
                    if (a.v[k] == v) ra = a.raw[k];
                    if (b.v[k] == v) rb = b.raw[k];
                }
                if (ra == rb) continue;
                smooth = smooth && m.HasVertexNormals() && ra >= 0 && rb >= 0 && ON_3dVector(m.m_N[ra]) * ON_3dVector(m.m_N[rb]) > 0.996;
            }
            if (smooth) flags[e] = kSoft | kSmooth;
        }
        // Points in the middle of a straight side go (both areas lose them).
        std::vector<char> straight(pts.size(), 0);
        for (const auto& [v, to2] : borders) {
            if (to2.size() != 2) continue;
            const int a = *to2.begin(), b = *std::next(to2.begin());
            ON_3dVector p = vec(a, v), q = vec(v, b);
            const double lp = p.Length(), lq = q.Length();
            if (lp > 0 && lq > 0 && p * q > 0 && ON_CrossProduct(p, q).Length() < 2e-4 * std::min(1.0, lp * lq / std::max(lp, lq) * 5)) straight[size_t(v)] = 1;
        }
        for (const auto& region : regions) {
            if (tris[size_t(region[0])].height < 1e-5) continue;  // no area at all
            FaceOut o;
            if (region.size() > 1)
                for (int t : region) o.triangles.push_back({pts[size_t(tris[size_t(t)].v[0])], pts[size_t(tris[size_t(t)].v[1])], pts[size_t(tris[size_t(t)].v[2])]});
            // Its border, side by side.
            std::map<int, std::vector<int>> next;
            bool plain = true;
            const int r = tris[size_t(region[0])].region;
            for (int t : region)
                for (int k = 0; k < 3; ++k) {
                    const int a = tris[size_t(t)].v[k], b = tris[size_t(t)].v[(k + 1) % 3];
                    const auto& on = edge[std::minmax(a, b)];
                    if (on.size() == 2 && tris[size_t(on[0].first)].region == r && tris[size_t(on[1].first)].region == r) continue;
                    next[a].push_back(b);
                }
            std::vector<std::vector<int>> loops;
            while (plain && !next.empty()) {
                // Along the border; back at a point passed already, what lies between is a loop of its own (loops may touch).
                std::vector<int> way{next.begin()->first};
                while (plain && !way.empty()) {
                    auto it = next.find(way.back());
                    if (it == next.end()) {
                        plain = way.size() == 1;
                        break;
                    }
                    const int v = it->second.back();
                    it->second.pop_back();
                    if (it->second.empty()) next.erase(it);
                    auto met = std::find(way.begin(), way.end(), v);
                    if (met == way.end()) {
                        way.push_back(v);
                        continue;
                    }
                    if (way.end() - met > 2) loops.emplace_back(met, way.end());  // there and back over one side: nothing
                    way.erase(met + 1, way.end());
                }
            }
            const ON_3dVector n = tris[size_t(region[0])].n;
            int outer = -1;
            std::vector<std::vector<P>> shown;
            for (const auto& loop : loops) {
                std::vector<P> l;
                std::vector<int> ids;
                for (int v : loop)
                    if (!straight[size_t(v)]) l.push_back(pts[size_t(v)]), ids.push_back(v);
                // A side keeps the softness of the piece it starts with.
                std::vector<int> f;
                for (size_t i = 0; i < loop.size(); ++i)
                    if (!straight[size_t(loop[i])]) {
                        auto it = flags.find(std::minmax(loop[i], loop[(i + 1) % loop.size()]));
                        f.push_back(it == flags.end() ? 0 : it->second);
                    }
                if (l.size() < 3 || newell(l).Length() < 1e-9) continue;  // a crack: no area
                sides(o, l, [&](size_t i) { return f[i]; });
                if (newell(l) * n > 0) {
                    if (outer >= 0) plain = false;  // two outsides
                    outer = int(shown.size());
                }
                shown.push_back(std::move(l));
            }
            if (!plain || outer < 0) {
                for (int t : region) {
                    if (tris[size_t(t)].height < 1e-5) continue;
                    FaceOut one;
                    for (int v : tris[size_t(t)].v) one.outer.push_back(pts[size_t(v)]);
                    sides(one, one.outer, [&](size_t i) {
                        const auto key = std::minmax(tris[size_t(t)].v[i], tris[size_t(t)].v[(i + 1) % 3]);
                        const auto& on = edge[key];
                        if (on.size() == 2 && tris[size_t(on[0].first)].region == r && tris[size_t(on[1].first)].region == r) return kSoft | kSmooth;
                        auto it = flags.find(key);
                        return it == flags.end() ? 0 : it->second;
                    });
                    out.faces.push_back(std::move(one));
                }
                continue;
            }
            o.outer = std::move(shown[size_t(outer)]);
            for (size_t i = 0; i < shown.size(); ++i)
                if (int(i) != outer) o.holes.push_back(std::move(shown[i]));
            out.faces.push_back(std::move(o));
        }
        ++rep.meshes;
        for (const auto& [e, f] : flags)
            if (f) return true;
        --rep.meshes;  // flat all over: nothing was approximated
        return true;
    }

    bool curve(const ON_Curve& c, Content& out)
    {
        std::vector<ON_3dPoint> p;
        ON_SimpleArray<ON_3dPoint> poly;
        if (c.IsPolyline(&poly) >= 2) {
            for (int i = 0; i < poly.Count(); ++i) p.push_back(poly[i]);
        } else {
            const int spans = c.SpanCount();
            if (spans < 1) return false;
            std::vector<double> t(size_t(spans) + 1);
            if (!c.GetSpanVector(t.data())) return false;
            p.push_back(c.PointAt(t[0]));
            // Halved until a piece turns less than 7.5 degrees (a circle in 48).
            std::function<void(double, double, int)> cut = [&](double a, double b, int depth) {
                const double mid = (a + b) / 2;
                const ON_3dVector ta = c.TangentAt(a + (b - a) * 1e-6), tm = c.TangentAt(mid), tb = c.TangentAt(b - (b - a) * 1e-6);
                const double cosine = std::min(ta * tm, tm * tb);
                if (depth < 8 && (depth < 1 || cosine < 0.99785)) {
                    cut(a, mid, depth + 1);
                    cut(mid, b, depth + 1);
                } else p.push_back(c.PointAt(b));
            };
            for (int i = 0; i < spans; ++i) {
                ON_Interval span(t[size_t(i)], t[size_t(i) + 1]);
                const ON_3dPoint a = c.PointAt(span[0]), b = c.PointAt(span[1]);
                if (c.IsLinear(1e-9) || (a.DistanceTo(b) > 0 && std::abs(c.PointAt(span.Mid()).DistanceTo((a + b) / 2)) < 1e-9 &&
                                         std::abs(c.TangentAt(span.Mid()) * c.TangentAt(span[0] + span.Length() * 1e-6)) > 1 - 1e-12 && c.Degree() == 1))
                    p.push_back(b);
                else cut(span[0], span[1], 0);
            }
        }
        LineOut l;
        for (const ON_3dPoint& q : p) {
            const P w = at(q);
            if (l.points.empty() || std::hypot(w[0] - l.points.back()[0], w[1] - l.points.back()[1], w[2] - l.points.back()[2]) >= kWeld) l.points.push_back(w);
        }
        if (l.points.size() > 3) {
            const P &a = l.points.front(), &b = l.points.back();
            if (std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) < kWeld) l.points.pop_back(), l.closed = true;
        }
        if (l.points.size() < 2) return false;
        out.lines.push_back(std::move(l));
        return true;
    }

    // ---- dimensions, texts and leaders (docs/commands/skp.md, section 10)
    int decimals = -1;  // the most a dimension shows: the file's own setting then, so SketchUp writes as many

    void edges(const std::vector<ON_3dPoint>& pts, Content& out) const
    {
        LineOut l;
        for (const ON_3dPoint& q : pts) {
            const P p = at(q);
            if (l.points.empty() || std::hypot(p[0] - l.points.back()[0], p[1] - l.points.back()[1], p[2] - l.points.back()[2]) >= kWeld) l.points.push_back(p);
        }
        if (l.points.size() > 1) out.lines.push_back(std::move(l));
    }
    static P vec(const ON_3dVector& v, double scale) { return {v.x * scale, v.y * scale, v.z * scale}; }

    // The number SketchUp would write itself is the one shown: only digits, and this length.
    bool measured(const std::string& text, double length)
    {
        if (text.empty() || text.find_first_not_of("0123456789.") != std::string::npos) return false;
        const size_t dot = text.find('.');
        const int places = dot == std::string::npos ? 0 : int(text.size() - dot - 1);
        if (std::abs(std::strtod(text.c_str(), nullptr) - length) > 0.5001 * std::pow(10.0, -places)) return false;
        decimals = std::max(decimals, std::min(places, 6));
        return true;
    }

    void annotation(const ON_Annotation& a, Content& out)
    {
        DimDrawing dr = anyDimensionDrawing(a, doc.effectiveDimStyle(a), doc.modelSpaceAnnotationScaling());
        dr.text = expandTextFields(doc, dr.text);
        if (const auto* d = ON_DimLinear::Cast(&a)) {
            // SketchUp's own: it measures between two points level with each other. Points that are not (a width taken from
            // a low corner to a high one): from the one nearer the line, and an edge up from the other.
            ON_3dPoint p1, p2, a1, a2, line, words;
            if (d->Get3dPoints(&p1, &p2, &a1, &a2, &line, &words) && a1.DistanceTo(a2) * scale >= kWeld) {
                const ON_3dVector o1 = a1 - p1, o2 = a2 - p2, off = o1.Length() <= o2.Length() ? o1 : o2;
                const ON_3dPoint q1 = a1 - off, q2 = a2 - off;
                const double length = a1.DistanceTo(a2);
                out.dims.push_back({at(q1), at(q2), vec(off, scale), measured(dr.text, length) ? std::string() : dr.text});
                edges({p1, q1}, out);
                edges({p2, q2}, out);
                return;
            }
        }
        if (dr.text.empty() && dr.lines.empty()) return;
        // A straight leader: SketchUp's own.
        if (const auto* l = ON_Leader::Cast(&a); l && !dr.text.empty()) {
            ON_3dPoint tip, end;
            if (l->PointCount() == 2 && l->Point3d(0, tip) && l->Point3d(1, end)) {
                out.texts.push_back({dr.text, at(tip), vec(end - tip, scale)});
                return;
            }
        }
        // The rest (radius, angle, ordinate, a leader with bends) as edges with the words by them.
        for (const auto& l : dr.lines) edges(l, out);
        for (size_t i = 0; i < dr.arrows.size(); ++i)
            if (i >= dr.arrowKinds.size() || ON_Arrowhead::arrow_type(dr.arrowKinds[i]) != ON_Arrowhead::arrow_type::None)
                edges({dr.arrows[i][1], dr.arrows[i][0], dr.arrows[i][2]}, out);
        if (!dr.text.empty()) out.texts.push_back({dr.text, at(dr.textCenter), std::nullopt});
    }

    // An object's (or a member's) own shape, uncoloured and untagged. False: SketchUp has no kind for it.
    const Content& shape(const std::shared_ptr<const ON_Geometry>& g)
    {
        auto [it, fresh] = shapes.emplace(g.get(), Content{});
        if (!fresh) return it->second;
        Content& c = it->second;
        if (SketchModel::isSketch(*g) && sketch(*g, c)) return c;
        if (const auto* a = ON_Annotation::Cast(g.get())) annotation(*a, c);
        else if (const auto* dot = ON_TextDot::Cast(g.get())) c.texts.push_back({expandTextFields(doc, annotationText(*dot)), at(dot->CenterPoint()), std::nullopt});
        else if (const auto* cv = ON_Curve::Cast(g.get())) curve(*cv, c);
        else if (ON_Mesh::Cast(g.get()) || ON_Brep::Cast(g.get()) || ON_Surface::Cast(g.get()) || ON_Extrusion::Cast(g.get()) || ON_SubD::Cast(g.get()))
            if (const auto m = exportMeshCached(g, quality)) meshed(*m, c);
        return c;
    }

    static void put(const Content& from, Content& to, int mat, int layer)
    {
        for (FaceOut f : from.faces) {
            if (f.material < 0) f.material = mat;
            f.layer = layer;
            to.faces.push_back(std::move(f));
        }
        for (LineOut l : from.lines) {
            l.layer = layer;
            to.lines.push_back(std::move(l));
        }
        for (DimOut d : from.dims) {
            d.layer = layer;
            to.dims.push_back(std::move(d));
        }
        for (TextOut t : from.texts) {
            t.layer = layer;
            to.texts.push_back(std::move(t));
        }
    }

    // ---- blocks
    ON_Xform inches(ON_Xform xf) const
    {
        for (int r = 0; r < 3; ++r) xf.m_xform[r][3] *= scale;
        return xf;
    }
    int define(const ON_UUID& id)
    {
        auto [it, fresh] = blockDef.emplace(id, -1);
        if (!fresh) return it->second;  // -1: empty, or being built (a block using itself)
        const BlockDefinition* b = doc.block(id);
        if (!b) return -1;
        DefOut d;
        d.name = b->name;
        d.description = b->description;
        for (const BlockMember& m : b->members) {
            if (!m.object.geometry) continue;
            const int mat = m.colorByParent ? -1 : material(m.object.color, &m.object.userStrings);
            if (const ON_InstanceRef* ref = instanceRef(m.object)) {
                const int inner = define(ref->m_instance_definition_uuid);
                if (inner >= 0) d.in.instances.push_back({inner, inches(ref->m_xform), m.object.name, mat, tag(m.object.layer), m.object.hidden});
                continue;
            }
            const Content& c = shape(m.object.geometry);
            if (c.empty()) continue;
            if (!m.object.hidden) put(c, d.in, mat, tag(m.object.layer));
            else {
                // Hidden: a group of its own that is hidden.
                DefOut g{m.object.name.empty() ? "Hidden" : m.object.name, "", true, {}};
                put(c, g.in, mat, -1);
                defs.push_back(std::move(g));
                d.in.instances.push_back({int(defs.size()) - 1, ON_Xform::IdentityTransformation, m.object.name, -1, tag(m.object.layer), true});
            }
        }
        if (d.in.empty()) return -1;
        defs.push_back(std::move(d));
        ++rep.blocks;
        return blockDef[id] = int(defs.size()) - 1;
    }

    // ---- the objects, in their groups
    struct Group {
        std::string name;
        std::vector<const Object*> objects;
        std::map<int, Group> groups;
    };
    void contents(const Group& g, Content& to, bool top)
    {
        for (const Object* o : g.objects) {
            const int layer = tag(o->layer);
            const int mat = material(o->color, &o->userStrings);
            if (const ON_InstanceRef* ref = instanceRef(*o)) {
                const int d = define(ref->m_instance_definition_uuid);
                if (d < 0) {
                    ++rep.skipped;
                    continue;
                }
                to.instances.push_back({d, inches(ref->m_xform), o->name, mat, layer, o->hidden});
                ++rep.instances;
                continue;
            }
            const Content& c = shape(o->geometry);
            if (c.empty()) {
                ++rep.skipped;
                continue;
            }
            const bool isCurve = ON_Curve::Cast(o->geometry.get()) != nullptr;
            const bool isSketch = isSketchObject(*o);
            if (isCurve && !isSketch) ++rep.curves;
            // Lying loose, as things drawn in SketchUp do: Sketch objects and curves, and what is alone in its group.
            // Everything else is a group of its own, so touching objects do not run into each other.
            const bool alone = !top && g.objects.size() == 1 && g.groups.empty();
            const bool annotationOnly = c.faces.empty() && c.lines.empty();  // a dimension or text: loose too
            if (!o->hidden && (alone || annotationOnly || (isSketch && !(top && isSketchGroup(*o))) || (isCurve && !isSketch))) {
                put(c, to, mat, layer);
                continue;
            }
            DefOut d{!o->name.empty() ? o->name : ON_Annotation::Cast(o->geometry.get()) ? "Dimension" : "Object", "", true, {}};
            put(c, d.in, mat, -1);
            defs.push_back(std::move(d));
            to.instances.push_back({int(defs.size()) - 1, ON_Xform::IdentityTransformation, o->name, -1, layer, o->hidden});
            ++rep.groups;
        }
        for (const auto& [id, inner] : g.groups) {
            DefOut d{inner.name.empty() ? "Group" : inner.name, "", true, {}};
            contents(inner, d.in, false);
            if (d.in.empty()) continue;
            defs.push_back(std::move(d));
            to.instances.push_back({int(defs.size()) - 1, ON_Xform::IdentityTransformation, inner.name, -1, -1, false});
            ++rep.groups;
        }
    }
};

// ---- to the file
struct Emitter {
    Writer& w;
    std::vector<int> material, layer;
    int lost = 0, split = 0, dims = 0, texts = 0;

    std::optional<int> handle(const std::vector<int>& table, int i) const
    {
        return i < 0 ? std::nullopt : std::optional<int>(table[size_t(i)]);
    }

    template <class To> void faces(To& to, Content& c)
    {
        for (FaceOut& f : c.faces) {
            sk::FaceOptions o;
            o.material = o.back_material = handle(material, f.material);
            o.layer = handle(layer, f.layer);
            o.holes = f.holes;
            if (!f.flags.empty())
                o.edge_flags = [&f](const P& a, const P& b) {
                    auto it = f.flags.find(side(a, b));
                    return it == f.flags.end() ? 0 : it->second;
                };
            try {
                to.add_face(f.outer, o);
                continue;
            } catch (const sk::SkpWriteError&) {
            }
            // Not flat enough for one face: in triangles, the sides between them soft.
            if (f.triangles.empty()) {
                std::map<sk::EntityId, sk::Vertex> points;
                std::vector<std::vector<sk::EntityId>> loops;
                std::vector<P> all;
                auto loop = [&](const std::vector<P>& l) {
                    auto& ids = loops.emplace_back();
                    for (const P& q : l) {
                        sk::Vertex v;
                        v.x = q[0], v.y = q[1], v.z = q[2];
                        points[sk::EntityId(all.size())] = v;
                        ids.push_back(sk::EntityId(all.size()));
                        all.push_back(q);
                    }
                };
                loop(f.outer);
                for (const auto& h : f.holes) loop(h);
                if (ON_3dVector n = Writer::newell(f.outer); n.Unitize())
                    for (const auto& t : sk::triangulate_face_3d(points, loops, {n.x, n.y, n.z}))
                        f.triangles.push_back({all[size_t(t[0])], all[size_t(t[1])], all[size_t(t[2])]});
            }
            std::set<std::pair<P, P>> own;
            for (size_t i = 0; i < f.outer.size(); ++i) own.insert(side(f.outer[i], f.outer[(i + 1) % f.outer.size()]));
            for (const auto& h : f.holes)
                for (size_t i = 0; i < h.size(); ++i) own.insert(side(h[i], h[(i + 1) % h.size()]));
            o.holes.clear();
            o.edge_flags = [&](const P& a, const P& b) {
                auto it = f.flags.find(side(a, b));
                return it != f.flags.end() ? it->second : own.count(side(a, b)) ? 0 : kSoft | kSmooth;
            };
            std::vector<FaceOut> made;
            for (const auto& t : f.triangles) {
                try {
                    to.add_face({t[0], t[1], t[2]}, o);
                    FaceOut one;
                    one.outer = {t[0], t[1], t[2]};
                    made.push_back(std::move(one));
                } catch (const sk::SkpWriteError&) {
                }
            }
            if (made.empty()) ++lost;
            else ++split;
            f.outer.clear();
            f.triangles.clear();
            for (const auto& m : made) f.triangles.push_back({m.outer[0], m.outer[1], m.outer[2]});
        }
        for (const LineOut& l : c.lines) {
            sk::PolylineOptions o;
            o.closed = l.closed;
            o.layer = handle(layer, l.layer);
            o.soft_edges = l.flags & kSoft;
            o.smooth_edges = l.flags & kSmooth;
            o.hidden_edges = l.flags & kHidden;
            try {
                to.add_polyline(l.points, o);
            } catch (const sk::SkpWriteError&) {
                ++lost;
            }
        }
        for (const DimOut& d : c.dims) {
            sk::DimensionOptions o;
            o.layer = handle(layer, d.layer);
            o.text = d.text;
            try {
                to.add_dimension(d.a, d.b, d.offset, o);
                ++dims;
            } catch (const sk::SkpWriteError&) {
                ++lost;
            }
        }
        for (const TextOut& t : c.texts) {
            sk::TextOptions o;
            o.layer = handle(layer, t.layer);
            if (!t.leader) o.leader_type = 0, o.display_leader = false;
            try {
                to.add_text(t.text, t.at, t.leader.value_or(P{0, 0, 0}), o);
                ++texts;
            } catch (const sk::SkpWriteError&) {
                ++lost;
            }
        }
    }

    template <class To> void instances(To& to, const Content& c, const std::vector<sk::ComponentDefinitionBuilder*>& made)
    {
        for (const InstanceOut& i : c.instances) {
            if (!made[size_t(i.def)]) continue;
            auto fill = [&](auto o) {
                if (!i.name.empty()) o.name = i.name;
                const auto& m = i.xf.m_xform;
                o.translation = {m[0][3], m[1][3], m[2][3]};
                o.matrix3x3 = sk::Matrix3x3{m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]};
                o.material = handle(material, i.material);
                o.layer = handle(layer, i.layer);
                o.hidden = i.hidden;
                return o;
            };
            if (w.defs[size_t(i.def)].group) to.add_group_instance(*made[size_t(i.def)], fill(sk::GroupInstanceOptions{}));
            else to.add_instance(*made[size_t(i.def)], fill(sk::InstanceOptions{}));
        }
    }
};

Tally tally(const Content& c, const std::vector<Tally>& defs)
{
    Tally t;
    auto p = [&](const P& q) { t.box.Set(ON_3dPoint(q[0], q[1], q[2]), t.box.IsValid()); };
    for (const FaceOut& f : c.faces) {
        if (f.outer.empty()) {
            t.faces += (long long)(f.triangles.size());
            for (const auto& tri : f.triangles)
                for (const P& q : tri) p(q);
        } else ++t.faces;
        for (const P& q : f.outer) p(q);
    }
    for (const LineOut& l : c.lines)
        for (const P& q : l.points) p(q);
    for (const InstanceOut& i : c.instances) {
        t.faces += defs[size_t(i.def)].faces;
        grow(t.box, defs[size_t(i.def)].box, i.xf);
    }
    return t;
}

Tally tally(const sk::SkpModel& m, const sk::Definition& d, std::map<sk::EntityId, Tally>& known, int depth)
{
    Tally t;
    t.faces = (long long)(d.faces.size());
    for (const auto& [k, v] : d.vertices) t.box.Set(ON_3dPoint(v.x, v.y, v.z), t.box.IsValid());
    for (const auto& i : d.instances) {
        if (!i.ref_idx || depth > 60) continue;
        auto def = m.definitions.find(*i.ref_idx);
        if (def == m.definitions.end()) continue;
        auto it = known.find(*i.ref_idx);
        if (it == known.end()) it = known.emplace(*i.ref_idx, tally(m, def->second, known, depth + 1)).first;
        const ON_Xform xf = skpPlacement(i.matrix, 1);
        t.faces += it->second.faces;
        grow(t.box, it->second.box, xf);
    }
    return t;
}

int lengthUnit(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Inches: return 0;
    case ON::LengthUnitSystem::Feet: return 1;
    case ON::LengthUnitSystem::Centimeters: return 3;
    case ON::LengthUnitSystem::Meters: return 4;
    default: return 2;
    }
}

}  // namespace

bool writeSkp(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality, SkpReport& report, std::string& error)
{
    const double scale = doc.units() == ON::LengthUnitSystem::None ? 1 / 25.4 : ON::UnitScale(doc.units(), ON::LengthUnitSystem::Inches);
    Writer w{doc, quality, report, scale};
    setDimensionModelUnits(doc.units());  // the worker process has no window to set it: the numbers as the model shows them
    Writer::Group top;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        Writer::Group* g = &top;
        for (auto r = o->groups.rbegin(); r != o->groups.rend(); ++r) {  // the outermost first
            g = &g->groups[r->id];
            g->name = r->name;
        }
        g->objects.push_back(o);
    }
    w.contents(top, w.root, true);
    if (w.root.empty()) {
        error = "there is nothing SketchUp has a kind for (surfaces, polysurfaces, SubD, meshes, curves, Sketch objects, blocks, dimensions and texts are written).";
        return false;
    }
    try {
        auto b = sk::create();
        sk::DocumentOptions d;
        d.length_unit = lengthUnit(doc.units());
        if (w.decimals >= 0) d.length_precision = w.decimals;
        b->set_document_options(d);
        Emitter e{w, {}, {}};
        for (const auto& m : w.materials)
            e.material.push_back(b->add_material(m.name, sk::Color4{std::uint8_t(m.colour.Red()), std::uint8_t(m.colour.Green()), std::uint8_t(m.colour.Blue()), 255},
                                                 m.opacity < 1 ? std::optional<double>(m.opacity) : std::nullopt));
        std::set<std::string> names{"Layer0", "Untagged"};
        for (int l : w.layers) {
            const Layer& from = doc.layers()[size_t(l)];
            std::string name = from.name;
            for (int k = 2; !names.insert(name).second; ++k) name = from.name + " " + std::to_string(k);
            sk::LayerOptions o;
            o.color = sk::Color4{std::uint8_t(from.color.Red()), std::uint8_t(from.color.Green()), std::uint8_t(from.color.Blue()), 255};
            o.hidden = !doc.layerShown(l);
            e.layer.push_back(b->add_layer(name, o));
        }
        std::vector<sk::ComponentDefinitionBuilder*> made(w.defs.size(), nullptr);
        std::vector<Tally> sums(w.defs.size());
        std::set<std::string> defNames;
        for (size_t i = 0; i < w.defs.size(); ++i) {
            DefOut& from = w.defs[i];
            std::string name = from.name;
            for (int k = 2; !defNames.insert(name).second; ++k) name = from.name + "#" + std::to_string(k - 1);
            sk::DefinitionOptions o;
            o.is_group = from.group;
            o.description = from.description;
            auto& to = b->add_component_definition(name, o);
            e.faces(to, from.in);
            e.instances(to, from.in, made);
            to.close();
            made[i] = &to;
            sums[i] = tally(from.in, sums);
        }
        e.faces(*b, w.root);
        e.instances(*b, w.root, made);
        const Tally want = tally(w.root, sums);
        // The camera: all of it from the south-west above, unless a named view is there.
        const ON_BoundingBox& box = want.box;
        ON_BoundingBox seen = box;  // with the dimensions and texts
        for (const DimOut& i : w.root.dims)
            for (const P* p : {&i.a, &i.b})
                for (double k : {0.0, 1.0}) seen.Set(ON_3dPoint((*p)[0] + k * i.offset[0], (*p)[1] + k * i.offset[1], (*p)[2] + k * i.offset[2]), seen.IsValid());
        for (const TextOut& i : w.root.texts) seen.Set(ON_3dPoint(i.at[0], i.at[1], i.at[2]), seen.IsValid());
        const double size = std::max(seen.Diagonal().Length(), 1.0);
        auto pt = [](const ON_3dPoint& p) { return P{p.x, p.y, p.z}; };
        sk::CameraOptions cam;
        cam.target = pt(seen.Center());
        cam.eye = pt(seen.Center() + ON_3dVector(-0.55, -0.95, 0.65) * size * 1.5);
        cam.up = P{0, 0, 1};
        b->set_camera(cam);
        std::set<std::string> scenes;
        for (const NamedView& v : doc.namedViews()) {
            const ON_Viewport& vp = v.view.m_vp;
            if (!vp.IsValidCamera() || !vp.IsValidFrustum()) continue;
            ON_3dPoint target = vp.TargetPoint();
            ON_3dVector dir = vp.CameraDirection();
            if (!dir.Unitize()) continue;
            if (!target.IsValid() || (target - vp.CameraLocation()) * dir <= 0) target = vp.CameraLocation() + dir * std::max(vp.FrustumNear() * 100, 1.0);
            sk::SceneOptions s;
            s.eye = w.at(vp.CameraLocation());
            s.target = w.at(target);
            s.up = P{vp.CameraUp().x, vp.CameraUp().y, vp.CameraUp().z};
            s.perspective = vp.IsPerspectiveProjection();
            if (s.perspective) s.fov = std::clamp(2 * std::atan(vp.FrustumTop() / vp.FrustumNear()) * 180 / ON_PI, 1.0, 120.0);
            else s.ortho_height = vp.FrustumHeight() * scale;
            std::string name = v.name.empty() ? "Scene" : v.name;
            for (int k = 2; !scenes.insert(name).second; ++k) name = v.name + " " + std::to_string(k);
            b->add_scene(name, s);
        }
        b->save(std::filesystem::u8path(path));

        report.faces = want.faces;
        report.materials = int(w.materials.size());
        report.tags = int(w.layers.size());
        report.scenes = int(scenes.size());
        report.dimensions = e.dims;
        report.texts = e.texts;
        report.box = box;
        for (ON_3dPoint* p : {&report.box.m_min, &report.box.m_max}) *p = *p / scale;
        if (e.lost) report.notes.push_back(std::to_string(e.lost) + (e.lost == 1 ? " face or edge was" : " faces or edges were") + " too small to write.");
        // Read back: as many faces, in the same box.
        const sk::SkpModel back = sk::SkpFile::open(std::filesystem::u8path(path)).parse({});
        std::map<sk::EntityId, Tally> known;
        const Tally got = tally(back, back.root(), known, 0);
        int dims = int(back.root().dimensions.size()), texts = int(back.root().texts.size());
        for (const auto& [id, def] : back.definitions) dims += int(def.dimensions.size()), texts += int(def.texts.size());
        if (dims != e.dims || texts != e.texts) {
            char text[200];
            std::snprintf(text, sizeof text, "CHECK IT: read back, the file has %d dimensions and %d texts instead of %d and %d.", dims, texts, e.dims, e.texts);
            report.notes.push_back(text);
        }
        const double off = std::max(got.box.m_min.DistanceTo(box.m_min), got.box.m_max.DistanceTo(box.m_max));
        if (got.faces != want.faces || !(off <= 0.01 + size * 1e-6)) {
            char text[200];
            std::snprintf(text, sizeof text, "CHECK IT: read back, the file has %lld faces instead of %lld, and its size differs by %g in.", got.faces, want.faces, off);
            report.notes.push_back(text);
        } else if (report.notes.empty() || report.notes.back().find("CHECK IT") != 0) report.notes.push_back("Read back and checked: the same faces and size.");
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

}  // namespace dn

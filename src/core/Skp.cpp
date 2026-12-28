// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Reading .skp and the process of its own (see Skp.h; writing: SkpWrite.cpp). OpenSKP gives the file's parts
// (definitions with their points, edges and faces, instances, tags, materials, scenes); what they become here is ours.
#include "core/Skp.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <unordered_map>

#include <openskp/parser.hpp>
#include <openskp/triangulator.hpp>

#include "core/Blocks.h"
#include "core/File3dm.h"
#include "core/NamedViews.h"
#include "core/SketchModel.h"

namespace dn {

// OpenSKP gives a placement as three rows of three, then where it is moved to, then (old files) one scale for all.
ON_Xform skpPlacement(const std::vector<double>& m, double scale)
{
    ON_Xform x = ON_Xform::IdentityTransformation;
    if (m.size() < 12) return x;
    const double s = m.size() > 12 && std::isfinite(m[12]) && m[12] != 0 ? m[12] : 1;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) x.m_xform[r][c] = m[size_t(r * 3 + c)] * s;
        x.m_xform[r][3] = m[size_t(9 + r)] * s * scale;
    }
    return x;
}

namespace {

namespace sk = openskp;
using Id = sk::EntityId;

ON_Xform matrixOf(const std::vector<double>& m, double scale) { return skpPlacement(m, scale); }

// SketchUp keeps points to a thousandth of an inch.
constexpr double kInchTolerance = 0.0005;

ON_Color colourOf(const sk::Material& m)
{
    const int alpha = int(std::lround((1 - std::clamp(m.transparency, 0.0, 1.0)) * 255));  // openNURBS: 0 is opaque
    return ON_Color(m.color[0], m.color[1], m.color[2], alpha);
}

// One piece of geometry made of a definition's own faces and edges.
struct Piece {
    std::shared_ptr<const ON_Geometry> geometry;
    std::string tag;  // "" untagged
    bool hidden = false;
    bool edgesOnly = false;
    ON_Color colour = ON_Color::UnsetColor;  // unset: what it is placed with
};

// The box of the shape itself (a Sketch object's planes reach a little past its faces).
ON_BoundingBox tight(const ON_Geometry& g)
{
    if (ON_InstanceRef::Cast(&g)) return g.BoundingBox();
    ON_BoundingBox b;
    const auto* brep = ON_Brep::Cast(&g);
    if (!brep) return g.BoundingBox();
    for (int i = 0; i < brep->m_V.Count(); ++i) b.Set(brep->m_V[i].point, b.IsValid());
    return b;
}

struct Reader {
    const sk::SkpModel& model;
    SkpReadOptions opt;
    Document& doc;
    SkpReport& rep;
    double scale;  // inches to the model's units
    std::map<std::string, int> layer;
    std::set<std::string> off;  // tags that are off
    std::map<Id, const sk::Material*> material;
    std::map<Id, int> uses;
    std::map<Id, bool> asSketch;
    std::map<Id, ON_UUID> blockOf;
    std::set<Id> building;
    std::set<std::string> blockNames;
    std::vector<BlockDefinition> blocks;
    std::map<Id, std::pair<long long, ON_BoundingBox>> placed;  // faces and box with everything in it, by definition
    struct Put {
        ON_UUID block = ON_nil_uuid;
        ON_Xform xf;
        Piece piece;
        std::string name;
        int layer = 0;
        ON_Color colour = ON_Color::UnsetColor;
        std::vector<GroupRef> groups;  // outermost first
        bool hidden = false;
        bool inGroup = false;
    };
    std::vector<Put> puts;
    ON_Color plain = ON_Color(228, 228, 224);  // what an unpainted face shows

    int layerOf(const std::string& tag) const
    {
        auto it = layer.find(tag);
        return it == layer.end() ? 0 : it->second;
    }
    const sk::Definition* definition(const std::optional<Id>& id) const
    {
        if (!id) return nullptr;
        auto it = model.definitions.find(*id);
        return it == model.definitions.end() ? nullptr : &it->second;
    }
    ON_Color faceColour(const sk::Face& f) const
    {
        for (const auto& m : {f.material_id, f.back_material_id})
            if (m)
                if (auto it = material.find(*m); it != material.end()) return colourOf(*it->second);
        return ON_Color::UnsetColor;
    }

    // ---- the tables
    void tables()
    {
        std::vector<Layer> layers;
        auto put = [&](const std::string& name, const ON_Color& c, bool shown) {
            if (layer.count(name)) return;
            layer[name] = int(layers.size());
            Layer l;
            l.name = name;
            l.color = c;
            l.visible = shown;
            layers.push_back(l);
        };
        // The untagged one first: it is the current layer, which is always on.
        const sk::Layer* zero = nullptr;
        for (const auto& l : model.layers)
            if (l.name == "Layer0" || l.name == "Untagged") {
                zero = &l;
                break;
            }
        put(zero ? zero->name : "Layer0", ON_Color(0, 0, 0), true);
        layer[""] = 0;
        for (const auto& l : model.layers) {
            if (l.name.empty()) continue;
            put(l.name, ON_Color(l.color[0], l.color[1], l.color[2]), !l.hidden);
            if (l.hidden && layerOf(l.name) != 0) off.insert(l.name);
        }
        rep.tags = int(layers.size()) - 1;
        doc.changeLayerTable(layers, 0);
        for (const auto& m : model.materials) {
            if (m.id) material[*m.id] = &m;
            ++rep.materials;
            if (m.texture) ++rep.textures;
        }
        if (model.face_front_color) {
            const auto& c = *model.face_front_color;
            plain = ON_Color(std::min<int>(c[0], 236), std::min<int>(c[1], 236), std::min<int>(c[2], 236));
        }
    }

    void count()
    {
        // Definitions the model uses, each once; how many instances each has.
        std::vector<const sk::Definition*> todo{&model.root()};
        std::set<Id> seen;
        std::vector<std::pair<size_t, Id>> sizes{{model.root().faces.size(), Id(-1)}};
        while (!todo.empty()) {
            const sk::Definition* d = todo.back();
            todo.pop_back();
            rep.notRead += int(d->dimensions.size() + d->texts.size() + d->section_planes.size() + d->construction_lines.size() +
                               d->construction_points.size());
            rep.definitionFaces += int(d->faces.size());
            for (const auto& i : d->instances)
                if (const auto* c = definition(i.ref_idx)) {
                    ++uses[*i.ref_idx];
                    if (seen.insert(*i.ref_idx).second) {
                        todo.push_back(c);
                        sizes.push_back({c->faces.size(), *i.ref_idx});
                    }
                }
        }
        rep.notRead += int(model.dimensions.size());
        std::sort(sizes.begin(), sizes.end());
        long long total = 0;
        for (const auto& [n, id] : sizes) {
            total += (long long)(n);
            asSketch[id] = int(n) <= opt.sketchFaces && total <= opt.sketchFacesTotal;
        }
    }

    // ---- a definition's own faces and edges
    std::vector<Piece> pieces(const sk::Definition& d, Id id, const ON_Xform& xf)
    {
        std::vector<Piece> out;
        if (d.faces.empty() && d.edges.empty()) return out;
        std::unordered_map<Id, ON_3dPoint> at;
        at.reserve(d.vertices.size());
        const bool same = xf.IsIdentity();
        for (const auto& [k, v] : d.vertices) {
            ON_3dPoint p(v.x * scale, v.y * scale, v.z * scale);
            at[k] = same ? p : xf * p;
        }
        ON_Xform turn = xf;  // how normals go
        if (!same) {
            for (int r = 0; r < 3; ++r) turn.m_xform[r][3] = 0;
            if (!turn.Invert()) return out;
            turn.Transpose();
        }
        struct Face {
            const sk::Face* f;
            std::vector<std::vector<Id>> loops;
            ON_3dVector normal;
            ON_Color colour;
        };
        std::map<std::pair<std::string, bool>, std::vector<Face>> parts;
        std::unordered_map<Id, int> edgeFaces;
        for (const auto& [k, f] : d.faces) {
            Face g{&f, {}, {}, faceColour(f)};
            for (const auto& loop : f.loops) {
                std::vector<Id> ids;
                for (const auto& c : loop) {
                    auto e = d.edges.find(c.edge_id);
                    if (e == d.edges.end()) continue;
                    ++edgeFaces[c.edge_id];
                    const Id v = c.orientation > 0 ? e->second.v1_id : e->second.v2_id;
                    if (at.count(v) && (ids.empty() || ids.back() != v)) ids.push_back(v);
                }
                while (ids.size() > 1 && ids.front() == ids.back()) ids.pop_back();
                if (ids.size() >= 3) g.loops.push_back(std::move(ids));
                else if (g.loops.empty()) break;
            }
            if (g.loops.empty()) continue;
            // Its front, from the loop as drawn (Newell), else as the file says.
            ON_3dVector n(0, 0, 0);
            const auto& o = g.loops[0];
            const auto raw = [&](Id v) {
                const auto& q = d.vertices.at(v);
                return ON_3dPoint(q.x, q.y, q.z);
            };
            const ON_3dPoint base = raw(o[0]);
            for (size_t i = 1; i + 1 < o.size(); ++i) n += ON_CrossProduct(raw(o[i]) - base, raw(o[i + 1]) - base);
            if (f.normal) {
                const ON_3dVector said((*f.normal)[0], (*f.normal)[1], (*f.normal)[2]);
                if (said.Length() > 0.5) n = said;
            }
            if (!n.Unitize()) continue;
            g.normal = same ? n : turn * n;
            if (!g.normal.Unitize()) continue;
            parts[{f.layer, f.hidden}].push_back(std::move(g));
        }
        for (auto& [key, faces] : parts) {
            const auto& [tag, hidden] = key;
            if (asSketch[id])
                if (auto g = sketch(d, faces, at)) {
                    // Every face painted: the object has the colour most of its faces have (the modes and files that
                    // know one colour an object).
                    std::map<unsigned, size_t> n;
                    for (const Face& f : faces) ++n[(unsigned)(f.colour)];
                    ON_Color most = ON_Color::UnsetColor;
                    if (!n.count((unsigned)(ON_Color::UnsetColor)))
                        most = ON_Color(std::max_element(n.begin(), n.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first);
                    out.push_back({std::move(g), tag, hidden, false, most});
                    ++rep.sketches;
                    continue;
                }
            std::map<unsigned, std::vector<const Face*>> byColour;
            for (const Face& f : faces) byColour[(unsigned)(f.colour)].push_back(&f);
            for (auto& [c, list] : byColour)
                if (auto g = mesh(d, list, at)) {
                    out.push_back({std::move(g), tag, hidden, false, list[0]->colour});
                    ++rep.meshes;
                }
        }
        // Edges no face uses, in runs.
        std::map<std::pair<std::string, bool>, std::vector<const sk::Edge*>> loose;
        for (const auto& [k, e] : d.edges)
            if (!edgeFaces.count(k) && at.count(e.v1_id) && at.count(e.v2_id) && at[e.v1_id].DistanceTo(at[e.v2_id]) > 0)
                loose[{e.layer, e.hidden}].push_back(&e);
        for (auto& [key, list] : loose)
            for (auto& g : wires(list, at)) {
                out.push_back({std::move(g), key.first, key.second, true});
                ++rep.curves;
            }
        return out;
    }

    template <class Faces, class Points> std::shared_ptr<const ON_Geometry> sketch(const sk::Definition& d, const Faces& faces, Points& at)
    {
        std::unordered_map<Id, int> index;
        std::vector<ON_3dPoint> pts;
        auto vi = [&](Id v) {
            auto [it, fresh] = index.emplace(v, int(pts.size()));
            if (fresh) pts.push_back(at[v]);
            return it->second;
        };
        std::map<std::pair<int, int>, int> made;
        std::map<Id, int> curves;
        std::vector<SketchModel::Edge> edges;
        std::vector<SketchModel::Face> out;
        for (const auto& f : faces) {
            for (const auto& loop : f.f->loops)
                for (const auto& c : loop) {
                    auto e = d.edges.find(c.edge_id);
                    if (e == d.edges.end() || !at.count(e->second.v1_id) || !at.count(e->second.v2_id)) return nullptr;
                    const int a = vi(e->second.v1_id), b = vi(e->second.v2_id);
                    if (a == b || !made.emplace(std::minmax(a, b), int(edges.size())).second) continue;
                    SketchModel::Edge g;
                    g.v[0] = a, g.v[1] = b;
                    g.soft = e->second.soft;
                    g.hidden = e->second.hidden;
                    if (e->second.curve_id) g.curve = curves.emplace(*e->second.curve_id, int(curves.size())).first->second;
                    edges.push_back(g);
                }
            SketchModel::Face g;
            for (size_t l = 0; l < f.loops.size(); ++l) {
                std::vector<int> ids;
                for (Id v : f.loops[l]) ids.push_back(vi(v));
                for (size_t i = 0; i < ids.size(); ++i)
                    if (!made.count(std::minmax(ids[i], ids[(i + 1) % ids.size()]))) return nullptr;
                (l == 0 ? g.outer : g.holes.emplace_back()) = std::move(ids);
            }
            g.normal = f.normal;
            g.color = f.colour;
            out.push_back(std::move(g));
        }
        SketchModel m(std::max(doc.absoluteTolerance(), kInchTolerance * scale));
        m.setRaw(pts, std::move(edges), std::move(out));
        auto g = m.toGeometry();
        if (g.size() != 1 || !g[0]->IsValid()) return nullptr;
        return std::shared_ptr<const ON_Geometry>(std::move(g[0]));
    }

    template <class Faces, class Points> std::shared_ptr<const ON_Geometry> mesh(const sk::Definition& d, const Faces& faces, Points& at)
    {
        // A mesh vertex for each corner, corners joined across smooth edges (so a rounded part shades as one).
        std::vector<std::pair<int, Id>> corner;
        std::vector<int> parent;
        std::vector<std::unordered_map<Id, int>> of(faces.size());
        auto root = [&](int i) {
            while (parent[size_t(i)] != i) i = parent[size_t(i)] = parent[size_t(parent[size_t(i)])];
            return i;
        };
        std::unordered_map<Id, int> first;  // a smooth edge: the first face on it
        for (size_t fi = 0; fi < faces.size(); ++fi) {
            for (const auto& loop : faces[fi]->loops)
                for (Id v : loop)
                    if (of[fi].emplace(v, int(corner.size())).second) {
                        parent.push_back(int(corner.size()));
                        corner.push_back({int(fi), v});
                    }
            for (const auto& loop : faces[fi]->f->loops)
                for (const auto& c : loop) {
                    auto e = d.edges.find(c.edge_id);
                    if (e == d.edges.end() || !(e->second.smooth || e->second.soft)) continue;
                    auto [it, fresh] = first.emplace(c.edge_id, int(fi));
                    if (fresh) continue;
                    for (Id v : {e->second.v1_id, e->second.v2_id}) {
                        auto a = of[size_t(it->second)].find(v), b = of[fi].find(v);
                        if (a != of[size_t(it->second)].end() && b != of[fi].end()) parent[size_t(root(a->second))] = root(b->second);
                    }
                }
        }
        std::vector<int> number(corner.size(), -1);
        auto m = std::make_shared<ON_Mesh>();
        std::vector<ON_3dVector> normals;
        for (size_t i = 0; i < corner.size(); ++i) {
            const int r = root(int(i));
            if (number[size_t(r)] < 0) {
                number[size_t(r)] = m->m_V.Count();
                m->SetVertex(m->m_V.Count(), at[corner[size_t(r)].second]);
                normals.push_back(ON_3dVector::ZeroVector);
            }
            number[i] = number[size_t(r)];
            normals[size_t(number[i])] += faces[size_t(corner[i].first)]->normal;
        }
        std::vector<std::pair<int, int>> whole;  // a face cut in triangles: the first and how many
        for (size_t fi = 0; fi < faces.size(); ++fi) {
            const auto& f = *faces[fi];
            const int firstFace = m->m_F.Count();
            auto add = [&](Id a, Id b, Id c, Id e, bool quad, bool turned = false) {
                const int q[4] = {number[size_t(of[fi].at(a))], number[size_t(of[fi].at(b))], number[size_t(of[fi].at(c))],
                                  quad ? number[size_t(of[fi].at(e))] : number[size_t(of[fi].at(c))]};
                if (q[0] == q[1] || q[1] == q[2] || q[0] == q[2] || (quad && (q[3] == q[0] || q[3] == q[1] || q[3] == q[2]))) return;
                ON_3dVector n = ON_CrossProduct(at[b] - at[a], at[c] - at[a]);
                if (quad) n += ON_CrossProduct(at[c] - at[a], at[e] - at[a]);
                if (n.Length() == 0) return;
                if (turned || n * f.normal >= 0) quad ? m->SetQuad(m->m_F.Count(), q[0], q[1], q[2], q[3]) : m->SetTriangle(m->m_F.Count(), q[0], q[1], q[2]);
                else quad ? m->SetQuad(m->m_F.Count(), q[3], q[2], q[1], q[0]) : m->SetTriangle(m->m_F.Count(), q[2], q[1], q[0]);
            };
            if (f.loops.size() == 1 && f.loops[0].size() == 3) add(f.loops[0][0], f.loops[0][1], f.loops[0][2], 0, false);
            else if (f.loops.size() == 1 && f.loops[0].size() == 4 && convex(f.loops[0], at)) add(f.loops[0][0], f.loops[0][1], f.loops[0][2], f.loops[0][3], true);
            else {
                sk::Vec3 n{0, 0, 1};
                if (const auto said = f.f->normal) n = *said;
                else {
                    std::vector<sk::Vec3> pts;
                    for (Id v : f.loops[0]) pts.push_back({d.vertices.at(v).x, d.vertices.at(v).y, d.vertices.at(v).z});
                    if (const auto c = sk::compute_face_normal(pts)) n = *c;
                }
                // All turned one way, by their sum: a sliver's own direction is not to be trusted.
                std::vector<std::array<Id, 3>> cut;
                ON_3dVector sum(0, 0, 0);
                for (const auto& t : sk::triangulate_face_3d(d.vertices, f.loops, n))
                    if (of[fi].count(t[0]) && of[fi].count(t[1]) && of[fi].count(t[2])) {
                        cut.push_back(t);
                        sum += ON_CrossProduct(at[t[1]] - at[t[0]], at[t[2]] - at[t[0]]);
                    }
                for (auto& t : cut) {
                    if (sum * f.normal < 0) std::swap(t[1], t[2]);
                    add(t[0], t[1], t[2], 0, false, true);
                }
            }
            if (m->m_F.Count() > firstFace + 1) whole.push_back({firstFace, m->m_F.Count() - firstFace});
        }
        if (m->m_F.Count() == 0) return nullptr;
        m->m_N.Reserve(int(normals.size()));
        for (ON_3dVector n : normals) {
            if (!n.Unitize()) n = ON_3dVector::ZAxis;
            m->m_N.Append(ON_3fVector(n));
        }
        m->ComputeFaceNormals();
        const int count = m->m_F.Count();
        m->Compact();
        if (!m->IsValid()) return nullptr;
        // Each such face one n-gon: drawn and picked as the one face it is.
        if (m->m_F.Count() == count)
            for (const auto& [from, n] : whole) {
                ON_SimpleArray<unsigned int> list(n);
                for (int i = 0; i < n; ++i) list.Append(unsigned(from + i));
                m->AddNgon(list, true);
            }
        return m;
    }

    template <class Points> static bool convex(const std::vector<Id>& q, Points& at)
    {
        ON_3dVector first;
        for (size_t i = 0; i < 4; ++i) {
            const ON_3dVector n = ON_CrossProduct(at[q[(i + 1) % 4]] - at[q[i]], at[q[(i + 2) % 4]] - at[q[(i + 1) % 4]]);
            if (n.Length() == 0) return false;
            if (i == 0) first = n;
            else if (n * first <= 0) return false;
        }
        return true;
    }

    template <class Points> std::vector<std::shared_ptr<const ON_Geometry>> wires(const std::vector<const sk::Edge*>& list, Points& at)
    {
        std::map<Id, std::vector<size_t>> meet;
        for (size_t i = 0; i < list.size(); ++i) meet[list[i]->v1_id].push_back(i), meet[list[i]->v2_id].push_back(i);
        std::vector<char> used(list.size(), 0);
        std::vector<std::shared_ptr<const ON_Geometry>> out;
        auto run = [&](Id from, size_t e) {
            ON_Polyline p;
            p.Append(at[from]);
            Id v = from;
            for (;;) {
                used[e] = 1;
                v = list[e]->v1_id == v ? list[e]->v2_id : list[e]->v1_id;
                if (at[v].DistanceTo(p[p.Count() - 1]) > 0) p.Append(at[v]);
                const auto& m = meet[v];
                if (m.size() != 2) break;
                const size_t next = m[0] == e ? m[1] : m[0];
                if (used[next]) break;
                e = next;
            }
            if (p.Count() < 2) return;
            auto c = std::make_shared<ON_PolylineCurve>(p);
            if (c->IsValid()) out.push_back(std::move(c));
        };
        for (const auto& [v, m] : meet)
            if (m.size() != 2)
                for (size_t e : m)
                    if (!used[e]) run(v, e);
        for (size_t e = 0; e < list.size(); ++e)
            if (!used[e]) run(list[e]->v1_id, e);
        return out;
    }

    // ---- a definition as a block (and those it holds, before it)
    ON_UUID block(Id id)
    {
        if (auto it = blockOf.find(id); it != blockOf.end()) return it->second;
        const sk::Definition* d = definition(id);
        if (!d || !building.insert(id).second) return ON_nil_uuid;
        BlockDefinition b;
        for (Piece& p : pieces(*d, id, ON_Xform::IdentityTransformation)) {
            BlockMember m;
            m.object.geometry = p.geometry;
            m.object.layer = layerOf(p.tag);
            m.object.hidden = p.hidden || off.count(p.tag);
            m.object.color = p.edgesOnly ? ON_Color(0, 0, 0) : p.colour;
            m.colorByParent = m.object.color == ON_Color::UnsetColor;
            b.members.push_back(std::move(m));
        }
        for (const auto& i : d->instances) {
            if (!i.ref_idx) continue;
            const ON_UUID inner = block(*i.ref_idx);
            const ON_Xform xf = matrixOf(i.matrix, scale);
            if (ON_UuidIsNil(inner) || !xf.IsValid() || std::abs(xf.Determinant()) < 1e-12) continue;
            auto ref = std::make_shared<ON_InstanceRef>();
            ref->m_instance_definition_uuid = inner;
            ref->m_xform = xf;
            ref->m_bbox = placed[*i.ref_idx].second;
            ref->m_bbox.Transform(xf);
            BlockMember m;
            m.object.geometry = ref;
            m.object.layer = layerOf(i.layer);
            m.object.hidden = i.hidden || off.count(i.layer);
            m.object.name = i.name;
            if (i.material_id)
                if (auto it = material.find(*i.material_id); it != material.end()) m.object.color = colourOf(*it->second);
            m.colorByParent = m.object.color == ON_Color::UnsetColor;
            b.members.push_back(std::move(m));
        }
        building.erase(id);
        if (b.members.empty()) return blockOf[id] = ON_nil_uuid;
        auto& [faces, box] = placed[id];
        faces = (long long)(d->faces.size());
        for (const BlockMember& m : b.members) box.Union(tight(*m.object.geometry));
        for (const auto& i : d->instances)
            if (i.ref_idx) faces += placed[*i.ref_idx].first;
        b.id = ON_CreateId();
        const std::string name = d->name.empty() ? (d->is_group ? "Group" : "Component") : d->name;
        b.name = name;
        for (int k = 2; !blockNames.insert(b.name).second; ++k) b.name = name + " " + std::to_string(k);
        b.description = d->description;
        blockOf[id] = b.id;
        ++rep.blocks;
        blocks.push_back(std::move(b));
        return blockOf[id];
    }

    // ---- what the model shows: groups placed once opened up into objects (grouped as they were), the rest instances
    void place(const sk::Definition& d, Id id, const ON_Xform& xf, const std::vector<GroupRef>& groups, const std::string& tag,
               const ON_Color& colour, bool hidden, const std::string& name)
    {
        for (Piece& p : pieces(d, id, xf)) {
            Put q;
            q.layer = layerOf(p.tag.empty() ? tag : p.tag);
            q.hidden = hidden || p.hidden;
            q.colour = p.edgesOnly ? ON_Color(0, 0, 0) : p.colour != ON_Color::UnsetColor ? p.colour : colour != ON_Color::UnsetColor ? colour : plain;
            q.name = name;
            q.groups = groups;
            q.inGroup = !groups.empty();
            q.piece = std::move(p);
            puts.push_back(std::move(q));
        }
        rep.faces += (long long)(d.faces.size());
        for (const auto& i : d.instances) {
            const sk::Definition* c = definition(i.ref_idx);
            const ON_Xform at = xf * matrixOf(i.matrix, scale);
            if (!c || !at.IsValid() || std::abs(at.Determinant()) < 1e-12) continue;
            const std::string inTag = i.layer.empty() ? tag : i.layer;
            // A tag that is off hides everything under it, whatever tags that has.
            const bool out = hidden || i.hidden || (!i.layer.empty() && off.count(i.layer));
            ON_Color own = colour;
            if (i.material_id)
                if (auto it = material.find(*i.material_id); it != material.end()) own = colourOf(*it->second);
            if ((i.is_group || c->is_group) && uses[*i.ref_idx] == 1 && !building.count(*i.ref_idx)) {
                auto g = groups;
                const std::string gname = !i.name.empty() ? i.name : c->name;
                g.push_back({doc.newGroupId(), gname});
                ++rep.groups;
                building.insert(*i.ref_idx);
                place(*c, *i.ref_idx, at, g, inTag, own, out, i.name);
                building.erase(*i.ref_idx);
                continue;
            }
            Put q;
            q.block = block(*i.ref_idx);
            if (ON_UuidIsNil(q.block)) continue;
            q.xf = at;
            q.layer = layerOf(inTag);
            q.hidden = out;
            q.colour = own != ON_Color::UnsetColor ? own : plain;
            q.name = i.name;
            q.groups = groups;
            puts.push_back(std::move(q));
            rep.faces += placed[*i.ref_idx].first;
            ++rep.instances;
        }
    }

    void views()
    {
        std::vector<NamedView> list;
        for (const auto& p : model.pages) {
            if (!p.eye || !p.target) continue;
            const ON_3dPoint eye((*p.eye)[0] * scale, (*p.eye)[1] * scale, (*p.eye)[2] * scale);
            const ON_3dPoint target((*p.target)[0] * scale, (*p.target)[1] * scale, (*p.target)[2] * scale);
            const ON_3dVector dir = target - eye;
            const double dist = dir.Length();
            if (!(dist > 0)) continue;
            ON_3dVector up = p.up ? ON_3dVector((*p.up)[0], (*p.up)[1], (*p.up)[2]) : ON_3dVector::ZAxis;
            if (ON_CrossProduct(dir, up).Length() <= 1e-9 * dist) up = std::abs(dir.x) + std::abs(dir.y) < 1e-6 * dist ? ON_3dVector::YAxis : ON_3dVector::ZAxis;
            NamedView v;
            v.name = p.name.empty() ? nextNamedViewName(list) : p.name;
            ON_Viewport& vp = v.view.m_vp;
            vp.SetProjection(p.parallel ? ON::parallel_view : ON::perspective_view);
            vp.SetCameraLocation(eye);
            vp.SetCameraDirection(dir);
            vp.SetCameraUp(up);
            const double half = p.parallel ? std::max(p.ortho_height * scale / 2, 1e-6) : 0;
            const double n = dist * 0.005, f = dist * 1000;
            const double t = p.parallel ? half : n * std::tan(std::clamp(p.fov, 1.0, 170.0) * ON_PI / 360);
            vp.SetFrustum(-t * 1.5, t * 1.5, -t, t, n, f);
            vp.SetScreenPort(0, 1500, 1000, 0, 0, 1);
            vp.SetTargetPoint(target);
            v.view.m_name = ON_wString(v.name.c_str());
            list = withNamedView(std::move(list), std::move(v));
        }
        rep.scenes = int(list.size());
        if (!list.empty()) doc.setNamedViews(std::move(list));
    }

    bool run(std::string& error)
    {
        tables();
        count();
        place(model.root(), Id(-1), ON_Xform::IdentityTransformation, {}, "", ON_Color::UnsetColor, false, "");
        doc.setBlocks(std::move(blocks));
        for (Put& p : puts) {
            ObjectId id = 0;
            if (ON_UuidIsNotNil(p.block)) {
                id = addInstance(doc, p.block, p.xf, p.layer);
            } else {
                std::shared_ptr<const ON_Geometry> g = p.piece.geometry;
                id = doc.add(*g, p.layer);
                if (id && p.inGroup && SketchModel::isSketch(*g)) setSketchGroup(doc, id, true);
            }
            if (!id) {
                ++rep.skipped;
                continue;
            }
            if (!p.name.empty()) doc.setObjectName(id, p.name);
            doc.setObjectColor(id, p.colour);
            if (!p.groups.empty()) doc.setGroups(id, {p.groups.rbegin(), p.groups.rend()});
            const Object* o = doc.find(id);
            if (o) rep.box.Union(tight(*o->geometry));
            if (p.hidden) doc.setState(id, true, false);
            if (p.hidden || !doc.layerShown(p.layer)) ++rep.hidden;
        }
        views();
        if (doc.objects().empty()) {
            const size_t parts = model.definitions.size();
            error = parts ? "its " + std::to_string(parts) + " components were found, but not where the model places them, so nothing could be "
                            "shown. Opening it in SketchUp and saving it again (as version 2017 or later) should help"
                          : "it is empty";
            return false;
        }
        if (model.unread_root_entities)
            rep.notes.push_back("NOT ALL OF IT WAS READ: " + std::to_string(model.unread_root_entities) + " things at the top level could not be read.");
        if (rep.skipped) rep.notes.push_back(std::to_string(rep.skipped) + " parts could not be added.");
        return true;
    }
};

ON::LengthUnitSystem openUnits(const sk::SkpModel& m)
{
    int u = m.units_options ? m.units_options->length_unit : -1;
    if (u < 0 && m.units) {
        const std::string& s = *m.units;
        if (s.find("nch") != std::string::npos || s.find("eet") != std::string::npos || s.find("oot") != std::string::npos ||
            s.find("ard") != std::string::npos)
            u = 0;
    }
    return u == 0 || u == 1 || u == 5 ? ON::LengthUnitSystem::Inches : ON::LengthUnitSystem::Millimeters;
}

std::string counted(long long n, const char* one, const char* many)
{
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

const char* unitsWord(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    default: return "model units";
    }
}

}  // namespace

bool readSkp(const std::string& path, const SkpReadOptions& options, Document& doc, SkpReport& report, std::string& error)
{
    try {
        const sk::SkpModel model = sk::SkpFile::open(std::filesystem::u8path(path)).parse({});
        report.version = model.version;
        while (!report.version.empty() && (report.version.front() == '{' || report.version.front() == ' ')) report.version.erase(0, 1);
        while (!report.version.empty() && (report.version.back() == '}' || report.version.back() == ' ')) report.version.pop_back();
        const ON::LengthUnitSystem units = options.units == ON::LengthUnitSystem::None ? openUnits(model) : options.units;
        doc.setUnits(units);
        Reader r{model, options, doc, report, ON::UnitScale(ON::LengthUnitSystem::Inches, units), {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}};
        return r.run(error);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

std::string skpReadLine(const SkpReport& r, const std::string& file, ON::LengthUnitSystem units)
{
    std::string s = file + " (SketchUp " + r.version.substr(0, r.version.find('.')) + "): " + counted(r.faces, "face", "faces");
    std::vector<std::string> parts;
    if (r.instances) parts.push_back(counted(r.instances, "component", "components") + " as instances of " + counted(r.blocks, "block", "blocks"));
    if (r.groups) parts.push_back(counted(r.groups, "group", "groups"));
    if (r.tags) parts.push_back(counted(r.tags, "tag as a layer", "tags as layers"));
    if (r.scenes) parts.push_back(counted(r.scenes, "scene as a named view", "scenes as named views"));
    for (const auto& p : parts) s += ", " + p;
    s += ".";
    if (r.sketches) s += " " + counted(r.sketches, "part is a Sketch object", "parts are Sketch objects") + " (PushPull works on them)";
    if (r.meshes) s += std::string(r.sketches ? ", " : " ") + counted(r.meshes, "part with many faces is a mesh", "parts with many faces are meshes");
    if (r.sketches || r.meshes) s += ".";
    s += std::string(" Units: ") + unitsWord(units) + ".";
    if (r.hidden) s += " " + counted(r.hidden, "object is hidden, as in the file.", "objects are hidden, as in the file.");
    if (r.textures) s += " " + counted(r.textures, "textured material shows only its average colour.", "textured materials show only their average colours.");
    if (r.notRead) s += " Left out: " + counted(r.notRead, "dimension, text, section plane or guide.", "dimensions, texts, section planes and guides.");
    for (const auto& n : r.notes) s += " " + n;
    return s;
}

std::string skpWriteLine(const SkpReport& r, const std::string& file)
{
    std::string s = "Exported " + file + " for SketchUp 2017 and later: " + counted(r.faces, "face", "faces");
    if (r.instances) s += ", " + counted(r.instances, "component", "components") + " of " + counted(r.blocks, "definition", "definitions");
    if (r.groups) s += ", " + counted(r.groups, "group", "groups");
    if (r.curves) s += ", " + counted(r.curves, "curve as edges", "curves as edges");
    if (r.dimensions) s += ", " + counted(r.dimensions, "dimension", "dimensions");
    if (r.texts) s += ", " + counted(r.texts, "text", "texts");
    if (r.tags) s += ", " + counted(r.tags, "tag", "tags");
    if (r.scenes) s += ", " + counted(r.scenes, "scene", "scenes");
    s += ".";
    if (r.meshes) s += " Curved surfaces are written as small flat faces.";
    if (r.skipped) s += " " + counted(r.skipped, "object has", "objects have") + " no kind in SketchUp (points, hatches, lights ...) and was left out.";
    for (const auto& n : r.notes) s += " " + n;
    return s;
}

// ---------------------------------------------------------------------------------------- the process of its own
namespace {

SkpWorker& worker()
{
    static SkpWorker w;
    return w;
}

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

// A folder of its own for the file in between, gone when done.
struct Scratch {
    std::filesystem::path dir;
    Scratch()
    {
        char id[64];
        ON_UuidToString(ON_CreateId(), id);
        std::error_code ec;
        dir = std::filesystem::temp_directory_path(ec) / (std::string("sophicfire-skp-") + id);
        std::filesystem::create_directory(dir, ec);
    }
    ~Scratch()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    std::string file(const char* name) const { return utf8(dir / name); }
};

std::string fileName(const std::string& path) { return utf8(std::filesystem::u8path(path).filename()); }

// The answer: "ok" or "failed" on the first line, the text after it.
bool answered(const std::string& file, bool& ok, std::string& text)
{
    std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
    std::string first;
    if (!in || !std::getline(in, first) || (first != "ok" && first != "failed")) return false;
    std::stringstream rest;
    rest << in.rdbuf();
    ok = first == "ok";
    text = rest.str();
    return true;
}

}  // namespace

void setSkpWorker(SkpWorker w) { worker() = std::move(w); }

int skpWorkerMain(const std::vector<std::string>& args)
{
    if (args.size() != 5) return 2;
    std::string text;
    bool ok = false;
    const auto began = std::chrono::steady_clock::now();
    if (args[0] == "read") {
        Document doc;
        SkpReport rep;
        SkpReadOptions o;
        o.units = ON::LengthUnitSystem(std::atoi(args[3].c_str()));
        std::string error;
        ok = readSkp(args[1], o, doc, rep, error);
        text = ok ? skpReadLine(rep, fileName(args[1]), doc.units()) : error;
        if (ok && !write3dm(doc, args[2], &error)) ok = false, text = error;
    } else if (args[0] == "write") {
        Document doc;
        SkpReport rep;
        std::string error;
        ok = read3dm(doc, args[1], &error);
        if (ok) {
            std::vector<ObjectId> ids;
            for (const Object& o : doc.objects()) ids.push_back(o.id);
            ok = writeSkp(doc, ids, args[2], std::atoi(args[3].c_str()), rep, error);
        }
        text = ok ? skpWriteLine(rep, fileName(args[2])) : error;
    } else return 2;
    if (ok) {
        char took[40];
        std::snprintf(took, sizeof took, " (%.1f s)", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        text += took;
    }
    std::ofstream out(std::filesystem::u8path(args[4]), std::ios::binary | std::ios::trunc);
    out << (ok ? "ok" : "failed") << "\n" << text;
    return out.good() ? 0 : 3;
}

bool loadSkp(Document& doc, const std::string& path, ON::LengthUnitSystem units, std::string& report)
{
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        report = "There is no file " + path + ".";
        return false;
    }
    const Scratch tmp;
    const std::string made = tmp.file("model.3dm"), answer = tmp.file("answer.txt");
    const std::vector<std::string> args{"read", path, made, std::to_string(int(units)), answer};
    std::string why;
    if (worker()) {
        if (!worker()(args, why)) {
            report = "Could not read " + fileName(path) + ": " + why;
            return false;
        }
    } else skpWorkerMain(args);
    bool ok = false;
    if (!answered(answer, ok, report)) {
        report = "Could not read " + fileName(path) + ": the reader gave no answer.";
        return false;
    }
    if (!ok) {
        report = "Could not read " + fileName(path) + ": " + report + ".";
        return false;
    }
    if (!read3dm(doc, made, &why)) {
        report = "Could not read " + fileName(path) + ": " + why;
        return false;
    }
    return true;
}

bool saveSkp(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality, std::string& report)
{
    const Scratch tmp;
    const std::string made = tmp.file("model.3dm"), answer = tmp.file("answer.txt"), out = tmp.file("model.skp");
    // A copy with only these objects goes to the worker (the geometry is shared, not copied).
    Document some;
    some.restoreFrom(doc);
    const std::set<ObjectId> keep(ids.begin(), ids.end());
    std::vector<ObjectId> drop;
    for (const Object& o : some.objects())
        if (!keep.count(o.id)) drop.push_back(o.id);
    for (ObjectId id : drop) some.remove(id);
    std::string why;
    if (some.objects().empty()) {
        report = "Nothing to export.";
        return false;
    }
    if (!write3dm(some, made, &why)) {
        report = "Could not export: " + why;
        return false;
    }
    const std::vector<std::string> args{"write", made, out, std::to_string(quality), answer};
    if (worker()) {
        if (!worker()(args, why)) {
            report = "Could not export " + fileName(path) + ": " + why;
            return false;
        }
    } else skpWorkerMain(args);
    bool ok = false;
    if (!answered(answer, ok, report)) {
        report = "Could not export " + fileName(path) + ": the writer gave no answer.";
        return false;
    }
    if (!ok) {
        report = "Could not export " + fileName(path) + ": " + report;
        return false;
    }
    // Only a whole, checked file replaces one that is there.
    std::error_code ec;
    std::filesystem::copy_file(std::filesystem::u8path(out), std::filesystem::u8path(path), std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        report = "The file could not be written: " + path;
        return false;
    }
    if (const size_t at = report.find("model.skp"); at != std::string::npos) report.replace(at, 9, fileName(path));
    return true;
}

}  // namespace dn

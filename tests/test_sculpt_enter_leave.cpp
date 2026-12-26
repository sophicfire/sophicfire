// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Roadmap 15, entering and leaving Sculpt on millions of faces (docs/commands/sculpt_ai.md, 11.4). What was made
// quicker must give what it gave: a mesh object's display mesh (its table of faces at a place is filled only where a
// corner needs it), the tree the brushes find faces by (its halves built on threads), the vertices joined at one place
// (sorted in quarters), and the outline a mesh keeps when Sculpt is left (handed on from Sculpt, not found again).
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/Sculpt.h"
#include "testing.h"

namespace {

// The display mesh of a mesh object as it was made before (its table filled for every corner of every face).
dn::DisplayMesh displayAsBefore(const ON_Mesh& m)
{
    constexpr double kCrease = 40.0 * ON_PI / 180.0;
    dn::DisplayMesh d = dn::displayOf(m);
    const size_t nf = d.faces.size();
    auto cornerCount = [&](size_t f) { return d.faces[f][3] == d.faces[f][2] ? 3 : 4; };
    std::vector<ON_3dVector> fn(nf, ON_3dVector::ZeroVector);
    for (size_t f = 0; f < nf; ++f) {
        const int n = cornerCount(f);
        ON_3dVector a = ON_3dVector::ZeroVector;  // Newell's normal: the polygon's area direction
        for (int k = 0; k < n; ++k) {
            const ON_3dPoint& p = d.vertices[size_t(d.faces[f][size_t(k)])];
            const ON_3dPoint& q = d.vertices[size_t(d.faces[f][size_t((k + 1) % n)])];
            a.x += (p.y - q.y) * (p.z + q.z);
            a.y += (p.z - q.z) * (p.x + q.x);
            a.z += (p.x - q.x) * (p.y + q.y);
        }
        if (a.Unitize()) fn[f] = a;
    }
    // The faces at each place (vertices at the same position count as one place), with each face's angle there.
    std::map<std::array<double, 3>, std::vector<std::pair<size_t, double>>> at;
    auto key = [&](int v) { const ON_3dPoint& p = d.vertices[size_t(v)]; return std::array<double, 3>{p.x, p.y, p.z}; };
    auto cornerAngle = [&](size_t f, int k) {
        const int n = cornerCount(f);
        const ON_3dPoint& p = d.vertices[size_t(d.faces[f][size_t(k)])];
        ON_3dVector u = d.vertices[size_t(d.faces[f][size_t((k + 1) % n)])] - p;
        ON_3dVector w = d.vertices[size_t(d.faces[f][size_t((k + n - 1) % n)])] - p;
        if (!u.Unitize() || !w.Unitize()) return 0.0;
        return std::acos(std::clamp(u * w, -1.0, 1.0));
    };
    for (size_t f = 0; f < nf; ++f)
        for (int k = 0; k < cornerCount(f); ++k) at[key(d.faces[f][size_t(k)])].push_back({f, cornerAngle(f, k)});
    const double cosCrease = std::cos(kCrease);
    std::map<std::pair<int, std::array<long long, 3>>, int> made;  // (vertex, rounded normal) -> its copy
    for (size_t f = 0; f < nf; ++f) {
        if (fn[f].IsZero()) continue;
        for (int k = 0; k < cornerCount(f); ++k) {
            const int v = d.faces[f][size_t(k)];
            if (d.normals[size_t(v)] * fn[f] >= cosCrease) continue;  // its own normal suits this face
            ON_3dVector n = ON_3dVector::ZeroVector;
            for (const auto& [g, angle] : at[key(v)])
                if (!fn[g].IsZero() && fn[g] * fn[f] >= cosCrease) n += angle * fn[g];
            if (!n.Unitize()) n = fn[f];
            const std::array<long long, 3> r{std::llround(n.x * 1e6), std::llround(n.y * 1e6), std::llround(n.z * 1e6)};
            auto [it, isNew] = made.try_emplace({v, r}, int(d.vertices.size()));
            if (isNew) {
                d.vertices.push_back(d.vertices[size_t(v)]);
                d.normals.push_back(n);
            }
            d.faces[f][size_t(k)] = it->second;
            if (k == 2 && cornerCount(f) == 3) d.faces[f][3] = it->second;
        }
    }
    if (made.empty()) return d;
    // Vertices no face uses any more (every corner of theirs took a copy) are left out.
    std::vector<int> to(d.vertices.size(), -1);
    dn::DisplayMesh out;
    for (auto& f : d.faces)
        for (int& v : f) {
            if (to[size_t(v)] < 0) {
                to[size_t(v)] = int(out.vertices.size());
                out.vertices.push_back(d.vertices[size_t(v)]);
                out.normals.push_back(d.normals[size_t(v)]);
            }
            v = to[size_t(v)];
        }
    out.faces = std::move(d.faces);
    return out;
}

bool same(const dn::DisplayMesh& a, const dn::DisplayMesh& b)
{
    if (a.vertices.size() != b.vertices.size() || a.normals.size() != b.normals.size() || a.faces != b.faces) return false;
    for (size_t k = 0; k < a.vertices.size(); ++k)
        if (!(a.vertices[k] == b.vertices[k]) || !(a.normals[k] == b.normals[k])) return false;
    return true;
}

// A grid over [0, w] x [0, w] with bumps; `own`: every face has its four vertices to itself.
ON_Mesh bumpy(int n, double w, bool own)
{
    ON_Mesh m;
    auto place = [&](int i, int j) {
        const double x = w * i / n, y = w * j / n;
        return ON_3dPoint(x, y, 0.6 * std::sin(1.3 * x) * std::cos(0.9 * y) + 0.2 * std::sin(4.1 * x + y));
    };
    if (!own) {
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) m.m_V.Append(ON_3fPoint(place(i, j)));
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                ON_MeshFace f;
                f.vi[0] = i + j * (n + 1), f.vi[1] = f.vi[0] + 1, f.vi[2] = f.vi[1] + n + 1, f.vi[3] = f.vi[0] + n + 1;
                m.m_F.Append(f);
            }
    } else {
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                ON_MeshFace f;
                const int at = m.m_V.Count();
                m.m_V.Append(ON_3fPoint(place(i, j))), m.m_V.Append(ON_3fPoint(place(i + 1, j)));
                m.m_V.Append(ON_3fPoint(place(i + 1, j + 1))), m.m_V.Append(ON_3fPoint(place(i, j + 1)));
                f.vi[0] = at, f.vi[1] = at + 1, f.vi[2] = at + 2, f.vi[3] = at + 3;
                m.m_F.Append(f);
            }
    }
    m.ComputeVertexNormals();
    return m;
}

// A box of 8 vertices (each corner's normal the average of three faces far apart), or of 24 (each face its own).
ON_Mesh box(bool shared)
{
    ON_Mesh m;
    const int quads[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    auto corner = [](int k) { return ON_3fPoint(float((k & 1) ^ ((k >> 1) & 1) ? 2 : 0), float((k >> 1) & 1 ? 3 : 0), float(k >= 4 ? 1.5 : 0)); };
    if (shared)
        for (int k = 0; k < 8; ++k) m.m_V.Append(corner(k));
    for (const auto& q : quads) {
        ON_MeshFace f;
        for (int c = 0; c < 4; ++c) {
            if (shared) f.vi[c] = q[c];
            else f.vi[c] = m.m_V.Count(), m.m_V.Append(corner(q[c]));
        }
        m.m_F.Append(f);
    }
    m.ComputeVertexNormals();
    return m;
}

// A cone of triangles round a pole, on a ring of quads.
ON_Mesh cone(int around)
{
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, 4));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < around; ++i) {
            const double u = 2 * ON_PI * i / around;
            m.m_V.Append(ON_3fPoint(float(std::cos(u)), float(std::sin(u)), float(-j)));
        }
    for (int i = 0; i < around; ++i) {
        ON_MeshFace t, q;
        t.vi[0] = 0, t.vi[1] = 1 + i, t.vi[2] = t.vi[3] = 1 + (i + 1) % around;
        q.vi[0] = 1 + i, q.vi[1] = 1 + around + i, q.vi[2] = 1 + around + (i + 1) % around, q.vi[3] = 1 + (i + 1) % around;
        m.m_F.Append(t), m.m_F.Append(q);
    }
    m.ComputeVertexNormals();
    return m;
}

using Segment = std::pair<std::array<double, 3>, std::array<double, 3>>;
std::array<double, 3> key(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }
// (A line's points as the single-precision mesh holds them: Sculpt's points are doubles, the mesh's vertices their
// nearest singles.)
std::array<double, 3> single(const ON_3dPoint& p) { return {double(float(p.x)), double(float(p.y)), double(float(p.z))}; }
void addSegment(std::multiset<Segment>& to, const ON_3dPoint& a, const ON_3dPoint& b)
{
    auto p = single(a), q = single(b);
    if (q < p) std::swap(p, q);
    to.insert({p, q});
}
std::multiset<Segment> segmentsOf(const std::vector<dn::WireSamples>& wires)
{
    std::multiset<Segment> out;
    for (const auto& w : wires)
        for (size_t k = 0; k + 1 < w.pts.size(); ++k) addSegment(out, w.pts[k], w.pts[k + 1]);
    return out;
}
std::multiset<Segment> openEdgesOf(const ON_Mesh& m)
{
    std::multiset<Segment> out;
    for (const auto& run : dn::meshEdgeRuns(m, true))
        for (size_t k = 0; k + 1 < run.size(); ++k) addSegment(out, run[k], run[k + 1]);
    return out;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    Session() { dn::rememberedSculpt() = dn::SculptSettings{}; }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    void drag(const ON_Line& ray, int part)
    {
        run.setCursorRay(ray, {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        run.input(in);
    }
    void stroke(const std::vector<ON_Line>& rays)
    {
        for (size_t k = 0; k <= rays.size(); ++k) drag(rays[std::min(k, rays.size() - 1)], k == 0 ? 0 : k == rays.size() ? 2 : 1);
    }
    std::shared_ptr<const ON_Geometry> geometry(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry : nullptr;
    }
};

ON_Line fromAbove(double x, double y) { return ON_Line(ON_3dPoint(x, y, 50), ON_3dPoint(x, y, -50)); }

}  // namespace

// A mesh object's display mesh is what it was, vertex for vertex: on meshes with corners that take normals of their
// own (a box of 8 vertices, a cone's pole, a box whose doubled vertices carry one normal each), on meshes with none (a
// bumpy sheet, a box of 24 vertices), with and without vertex normals of the mesh's own, in single and double precision.
TEST(sculpt_enter_leave_display_mesh_as_before)
{
    std::vector<ON_Mesh> meshes{box(true), box(false), cone(12), cone(5), bumpy(24, 6, false), bumpy(9, 6, true)};
    {
        ON_Mesh doubled = box(false);  // every vertex of a corner given the corner's averaged normal
        const ON_Mesh avg = box(true);
        for (int v = 0; v < doubled.VertexCount(); ++v)
            for (int k = 0; k < 8; ++k)
                if (doubled.m_V[v] == avg.m_V[k]) doubled.m_N[v] = avg.m_N[k];
        meshes.push_back(doubled);
        ON_Mesh bare = cone(7);
        bare.m_N.Destroy();
        meshes.push_back(bare);
        ON_Mesh dbl = cone(9);
        dbl.UpdateDoublePrecisionVertices();
        meshes.push_back(dbl);
    }
    int withCopies = 0;
    for (const ON_Mesh& m : meshes) {
        const dn::DisplayMesh now = dn::displayOfMeshObject(m), before = displayAsBefore(m);
        CHECK(same(now, before));
        if (now.vertices.size() > size_t(m.VertexCount())) ++withCopies;
        CHECK(now.faces.size() == size_t(m.FaceCount()));
    }
    CHECK(withCopies >= 4);  // (the cases above do reach the corners that take a normal of their own)
}

// The tree of a mesh big enough for its halves to be built on threads answers as a search through every point and
// face does; built apart from the reading (as entering Sculpt does) it answers the same.
TEST(sculpt_enter_leave_tree_built_on_threads_answers_as_a_search)
{
    const ON_Mesh m = bumpy(420, 30, false);  // 176 400 faces
    auto net = dn::sculptNetOf(m);
    auto apart = dn::sculptNetOf(m, false);
    CHECK(net && apart);
    if (!net || !apart) return;
    CHECK(!apart->bvh && net->bvh);
    dn::sculptBuildTree(*apart);
    CHECK(bool(apart->bvh));
    int checked = 0;
    for (int k = 0; k < 40; ++k) {
        const double x = 0.37 + 0.731 * k, y = 29.5 - 0.693 * k, r = 0.05 + 0.11 * (k % 9);
        const ON_3dPoint c(x, y, 0.3 * std::sin(double(k)));
        std::vector<int> want;
        for (size_t p = 0; p < net->S.size(); ++p)
            if (net->S[p].DistanceTo(c) <= r) want.push_back(int(p));
        auto got = dn::sculptPointsNear(*net, c, r), got2 = dn::sculptPointsNear(*apart, c, r);
        std::sort(got.begin(), got.end()), std::sort(got2.begin(), got2.end());
        CHECK(got == want);
        CHECK(got2 == want);
        checked += int(want.size());
        // A ray straight down meets the sheet at its height there (the nearest of the faces' two triangles).
        const auto hit = dn::sculptRayHit(*net, fromAbove(x, y)), hit2 = dn::sculptRayHit(*apart, fromAbove(x, y));
        CHECK(hit && hit2);
        if (!hit || !hit2) continue;
        CHECK(hit->point.DistanceTo(hit2->point) == 0);
        CHECK(std::abs(hit->point.x - x) < 1e-9 && std::abs(hit->point.y - y) < 1e-9);
        const int i = std::min(419, int(x / 30 * 420)), j = std::min(419, int(y / 30 * 420));
        double lo = 1e9, hi = -1e9;
        for (int v : {i + j * 421, i + 1 + j * 421, i + (j + 1) * 421, i + 1 + (j + 1) * 421}) lo = std::min(lo, m.Vertex(v).z), hi = std::max(hi, m.Vertex(v).z);
        CHECK(hit->point.z >= lo - 1e-9 && hit->point.z <= hi + 1e-9);
    }
    CHECK(checked > 2000);
}

// More than 400 000 vertices, four at every place inside the sheet: they are joined into the sheet's points, every
// vertex with the point at its place, the points numbered in the order of their first vertices.
TEST(sculpt_enter_leave_vertices_joined_when_sorted_in_quarters)
{
    const int n = 330;
    const ON_Mesh m = bumpy(n, 30, true);  // 435 600 vertices
    CHECK(m.VertexCount() > 400000);
    const auto net = dn::sculptNetOf(m, false);
    CHECK(bool(net));
    if (!net) return;
    CHECK(net->P.size() == size_t(n + 1) * size_t(n + 1));
    CHECK(net->vertexPoint.size() == size_t(m.VertexCount()));
    std::map<std::array<double, 3>, int> first;  // each place's first vertex's number among the places
    bool placesRight = true, orderRight = true;
    for (int v = 0; v < m.VertexCount(); ++v) {
        const int p = net->vertexPoint[size_t(v)];
        if (p < 0 || size_t(p) >= net->P.size() || !(net->P[size_t(p)] == m.Vertex(v))) {
            placesRight = false;
            break;
        }
        const auto [it, isNew] = first.try_emplace(key(m.Vertex(v)), int(first.size()));
        if (it->second != p) orderRight = false;
    }
    CHECK(placesRight);
    CHECK(orderRight);
    CHECK(first.size() == net->P.size());
}

// Leaving Sculpt, a mesh's outline is handed on from the one Sculpt drew. It is the mesh's open edges as the views
// find them: after strokes that move points, after a stroke that changes the faces (dynamic topology), on a sheet whose
// faces each have their own vertices; a closed mesh has none.
TEST(sculpt_enter_leave_outline_handed_on_is_the_open_edges)
{
    struct Case {
        ON_Mesh mesh;
        bool topology;
    };
    ON_Mesh triangles = bumpy(40, 8, false);
    triangles.ConvertQuadsToTriangles();
    std::vector<Case> cases{{bumpy(40, 8, false), false}, {bumpy(30, 8, true), false}, {triangles, true}, {cone(16), false}};
    {
        ON_Mesh closed = box(true);
        cases.push_back({closed, false});
    }
    for (size_t c = 0; c < cases.size(); ++c) {
        Session s;
        const auto id = s.doc.add(cases[c].mesh);
        s.doc.setSelection({id});
        const auto before = s.geometry(id);
        s.type({"Sculpt", "Symmetry=Off", cases[c].topology ? "DynamicTopology=All" : "DynamicTopology=Off", "Brush=Clay", "Radius=1.2", "Strength=80"});
        if (cases[c].topology) s.type({"Detail=0.08"});
        if (c == 3) {
            s.stroke({ON_Line(ON_3dPoint(50, 0.1, -0.5), ON_3dPoint(-50, 0.1, -0.5)), ON_Line(ON_3dPoint(50, 0.3, -0.4), ON_3dPoint(-50, 0.3, -0.4))});
        } else if (c == 4) {
            s.stroke({ON_Line(ON_3dPoint(1, 1.5, 50), ON_3dPoint(1, 1.5, -50)), ON_Line(ON_3dPoint(1.2, 1.6, 50), ON_3dPoint(1.2, 1.6, -50))});
        } else {
            // Along the sheet's border and across its middle.
            s.stroke({fromAbove(0.3, 0.4), fromAbove(1.0, 0.3), fromAbove(1.8, 0.2), fromAbove(2.6, 0.3)});
            s.stroke({fromAbove(3, 4), fromAbove(3.6, 4.2), fromAbove(4.2, 4.1), fromAbove(4.8, 4.4)});
        }
        s.run.input({dn::Input::Kind::Enter});
        CHECK(!s.run.active());
        const auto g = s.geometry(id);
        const auto* m = ON_Mesh::Cast(g.get());
        CHECK(m && g != before);
        if (!m) continue;
        if (cases[c].topology) CHECK(m->FaceCount() != cases[c].mesh.FaceCount());
        const auto outline = dn::cachedOutline(g);
        CHECK(bool(outline));
        if (!outline) continue;
        const auto handed = segmentsOf(*outline), found = openEdgesOf(*m);
        CHECK(handed == found);
        if (c == 4) CHECK(found.empty());
        else CHECK(found.size() >= 16);
    }
}

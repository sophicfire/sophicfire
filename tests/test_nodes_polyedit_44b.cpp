// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44B (docs/commands/nodes_poly_edit.md): polygon edits on groups (extrude, inset, bevel, bridge, split) with the
// attributes and groups carried to the new elements exactly, Repair Mesh on deliberately broken meshes, Cache to Disk
// (hit, miss, invalidate, clear), and batch 43's leftovers (For Each on some groups or by value, Split by Value, Delete
// and Split by Group on edge and corner groups, remove() on corners and edges).
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#include <set>

#include "core/Document.h"
#include "core/PolyEdit.h"
#include "core/SubDNet.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/ElementCode.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/LoopBlocks.h"
#include "core/nodes/NodeCache.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {

// A flat grid of nx × ny quads in the XY plane, 1 apart, its points shared.
std::shared_ptr<ON_Mesh> grid(int nx, int ny, double z = 0)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m->m_V.Append(ON_3fPoint(float(i), float(j), float(z)));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            ON_MeshFace f;
            f.vi[0] = j * (nx + 1) + i;
            f.vi[1] = f.vi[0] + 1;
            f.vi[2] = f.vi[1] + nx + 1;
            f.vi[3] = f.vi[0] + nx + 1;
            m->m_F.Append(f);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// A closed cube, faces facing out, points shared (or, `split`, each face with its own four points).
std::shared_ptr<ON_Mesh> cube(double x0 = 0, double s = 1, bool split = false)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, 0, 0),     ON_3dPoint(x0 + s, 0, 0),     ON_3dPoint(x0 + s, s, 0),     ON_3dPoint(x0, s, 0),
                             ON_3dPoint(x0, 0, s),     ON_3dPoint(x0 + s, 0, s),     ON_3dPoint(x0 + s, s, s),     ON_3dPoint(x0, s, s)};
    const int F[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    auto m = std::make_shared<ON_Mesh>();
    if (!split) {
        for (const ON_3dPoint& p : c) m->m_V.Append(ON_3fPoint(p));
        for (const auto& f : F) m->SetQuad(m->m_F.Count(), f[0], f[1], f[2], f[3]);
    } else {
        for (const auto& f : F) {
            const int b = m->m_V.Count();
            for (int k = 0; k < 4; ++k) m->m_V.Append(ON_3fPoint(c[f[k]]));
            m->SetQuad(m->m_F.Count(), b, b + 1, b + 2, b + 3);
        }
    }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

std::shared_ptr<const ON_Geometry> withCols(std::shared_ptr<const ON_Geometry> g, std::vector<std::shared_ptr<at::Column>> cols)
{
    auto a = std::make_shared<at::Attributes>();
    for (auto& c : cols) a->columns.push_back(c);
    return at::withAttributes(g, a);
}

std::shared_ptr<at::Column> faceGroup(const char* name, size_t n, std::initializer_list<int> on)
{
    auto c = at::makeColumn(name, at::Domain::Face, at::AType::Flag, n);
    for (int i : on) c->flag[size_t(i)] = 1;
    return c;
}

struct S {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    S() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    NodeId holding(std::shared_ptr<const ON_Geometry> geom)
    {
        const NodeId id = g.add("geometry");
        g.setValue(id, "Geometry", {Value::geometry(std::move(geom))});
        return id;
    }
    NodeId node(const char* kind, NodeId from, std::initializer_list<std::pair<const char*, Value>> values = {}, const char* in = "Geometry",
                const char* out = "Geometry")
    {
        const NodeId id = g.add(kind);
        for (const auto& [k, v] : values) g.setValue(id, k, {v});
        if (from) {
            std::string why;
            CHECK(g.connect(from, out, id, in, &why));
        }
        return id;
    }
    std::shared_ptr<const ON_Geometry> geom(NodeId id, size_t o = 0, size_t i = 0)
    {
        const NodeState* s = g.state(id);
        if (!s || s->outputs.size() <= o || s->outputs[o].size() <= i) return nullptr;
        const auto* gp = s->outputs[o][i].asGeometry();
        return gp ? *gp : nullptr;
    }
    size_t count(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        return s && s->outputs.size() > o ? s->outputs[o].size() : 0;
    }
    std::string error(NodeId id)
    {
        const NodeState* s = g.state(id);
        return s ? s->error : "no state";
    }
};

const ON_Mesh* meshOf(const std::shared_ptr<const ON_Geometry>& g) { return g ? ON_Mesh::Cast(g.get()) : nullptr; }

long long inGroup(const std::shared_ptr<const ON_Geometry>& g, const char* name)
{
    const at::AttrPtr a = at::attributesOf(g);
    const at::Column* c = a ? a->find(name) : nullptr;
    if (!c) return -1;
    long long n = 0;
    for (unsigned char f : c->flag) n += f ? 1 : 0;
    return n;
}

// Open edges (one face) of a mesh, its points welded by place.
int nakedEdges(const ON_Mesh& m)
{
    dn::PolyMesh pm = dn::polyFromMesh(m);
    const auto e = dn::polyEdges(pm);
    int n = 0;
    for (size_t i = 0; i < e.ends.size(); ++i) n += e.faces[i].size() == 1 ? 1 : 0;
    return n;
}

double signedVolume(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int n = F.IsQuad() ? 4 : 3;
        for (int i = 1; i + 1 < n; ++i)
            v += ON_DotProduct(ON_3dVector(m.Vertex(F.vi[0])), ON_CrossProduct(ON_3dVector(m.Vertex(F.vi[i])), ON_3dVector(m.Vertex(F.vi[i + 1]))));
    }
    return v / 6;
}

double faceArea(const ON_Mesh& m, int f)
{
    const ON_MeshFace& F = m.m_F[f];
    const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
    return 0.5 * ON_CrossProduct(c - a, F.IsQuad() ? d - b : c - b).Length() * (F.IsQuad() ? 1 : 1);
}

}  // namespace

// Extrude: a region of two faces moves as one (6 sides), each face on its own (8 sides); groups and attributes follow
// from the face (or point) each new element came from; Scale By an attribute.
TEST(nodes_44b_extrude)
{
    S s;
    auto h = at::makeColumn("h", at::Domain::Face, at::AType::Number, 9);
    for (size_t i = 0; i < 9; ++i) h->num[i] = double(i) * 10;
    auto id = at::makeColumn("id", at::Domain::Point, at::AType::Integer, 16);
    for (size_t i = 0; i < 16; ++i) id->ints[i] = (long long)i + 100;
    auto corner = at::makeColumn("uvk", at::Domain::Vertex, at::AType::Number, 36);
    for (size_t i = 0; i < 36; ++i) corner->num[i] = double(i);
    const auto g = withCols(grid(3, 3), {faceGroup("win", 9, {4, 5}), h, id, corner});
    const NodeId src = s.holding(g);
    const NodeId ex = s.node("poly.extrude", src, {{"Group", Value::text("win")}, {"Distance", Value::number(2)}});
    const NodeId each = s.node("poly.extrude", src, {{"Group", Value::text("win")}, {"Distance", Value::number(1)}, {"Each Face", Value::boolean(true)}});
    const NodeId byAttr = s.node("poly.extrude", src,
                                 {{"Group", Value::text("win")}, {"Distance", Value::number(0.1)}, {"Each Face", Value::boolean(true)}, {"Scale By", Value::text("h")}});
    s.run();
    CHECK(s.error(ex).empty());
    const ON_Mesh* m = meshOf(s.geom(ex));
    CHECK(m && m->FaceCount() == 9 + 6);
    CHECK(inGroup(s.geom(ex), "extruded") == 2 && inGroup(s.geom(ex), "sides") == 6);
    CHECK(inGroup(s.geom(ex), "win") == 2);  // the sides leave the group used to pick
    if (m) {
        const at::AttrPtr a = at::attributesOf(s.geom(ex));
        const at::Column* hc = a->find("h");
        const at::Column* top = a->find("extruded");
        const at::Column* sides = a->find("sides");
        const at::Column* ids = a->find("id");
        CHECK(hc && top && sides && ids && hc->size() == size_t(m->FaceCount()) && ids->size() == size_t(m->VertexCount()));
        int good = 0;
        for (int f = 0; f < m->FaceCount(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            double z = 0;
            for (int k = 0; k < 4; ++k) z += m->Vertex(F.vi[k]).z / 4;
            if (top->flag[size_t(f)]) good += std::fabs(z - 2) < 1e-9 && (hc->num[size_t(f)] == 40 || hc->num[size_t(f)] == 50) ? 1 : 0;
            if (sides->flag[size_t(f)]) good += std::fabs(z - 1) < 1e-9 && (hc->num[size_t(f)] == 40 || hc->num[size_t(f)] == 50) ? 1 : 0;
        }
        CHECK(good == 8);
        // Every point carries the id of the point it came from (a moved copy: the point under it).
        int idsOk = 0;
        for (int v = 0; v < m->VertexCount(); ++v) {
            const ON_3dPoint p = m->Vertex(v);
            idsOk += ids->ints[size_t(v)] == 100 + (long long)(std::lround(p.y) * 4 + std::lround(p.x)) ? 1 : 0;
        }
        CHECK(idsOk == m->VertexCount());
        // Corners: a top face's corners carry its old corners' values.
        const at::Column* uv = a->find("uvk");
        CHECK(uv && uv->size() == size_t(4 * m->FaceCount()));
        bool cornersOk = true;
        for (int f = 0; f < m->FaceCount(); ++f)
            if (top->flag[size_t(f)]) {
                const int src4 = hc->num[size_t(f)] == 40 ? 4 : 5;
                std::set<double> want, got;
                for (int k = 0; k < 4; ++k) {
                    want.insert(double(src4 * 4 + k));
                    got.insert(uv->num[size_t(f * 4 + k)]);
                }
                cornersOk = cornersOk && want == got;
            }
        CHECK(cornersOk);
        CHECK(nakedEdges(*m) == 12);  // the grid's border only
    }
    const ON_Mesh* e = meshOf(s.geom(each));
    CHECK(e && e->FaceCount() == 9 + 8 && inGroup(s.geom(each), "sides") == 8);
    const ON_Mesh* b = meshOf(s.geom(byAttr));
    CHECK(b);
    if (b) {
        const at::AttrPtr a = at::attributesOf(s.geom(byAttr));
        const at::Column* top = a->find("extruded");
        double zs[2] = {0, 0};
        int k = 0;
        for (int f = 0; f < b->FaceCount() && k < 2; ++f)
            if (top->flag[size_t(f)]) zs[k++] = b->Vertex(b->m_F[f].vi[0]).z;
        CHECK(std::fabs(zs[0] - 4) < 1e-6 && std::fabs(zs[1] - 5) < 1e-6);  // 0.1 × h (40, 50)
    }
}

// Extrude along a vector, a closed box's top: still closed; a group missing, an edge group: clear errors.
TEST(nodes_44b_extrude_closed_and_errors)
{
    S s;
    const NodeId src = s.holding(withCols(cube(), {faceGroup("top", 6, {1})}));
    const NodeId ex = s.node("poly.extrude", src, {{"Group", Value::text("top")}, {"Distance", Value::number(1)}, {"Direction", Value::vector(ON_3dVector(0.5, 0, 1))}});
    const NodeId bad = s.node("poly.extrude", src, {{"Group", Value::text("nope")}});
    s.run();
    const ON_Mesh* m = meshOf(s.geom(ex));
    CHECK(m && m->FaceCount() == 10 && nakedEdges(*m) == 0);
    if (m) {
        CHECK(std::fabs(signedVolume(*m) - 2.0) < 1e-6);  // a sheared prism on the cube: volume 1 + 1
        CHECK(m->BoundingBox().m_max.x > 1.49);
    }
    CHECK(s.error(bad).find("no group \"nope\"") != std::string::npos && s.error(bad).find("top") != std::string::npos);
}

// Inset: each face on its own (4 ring faces each, inner area (1 - 2w)²), a region as one (6 ring faces), Depth.
TEST(nodes_44b_inset)
{
    S s;
    const NodeId src = s.holding(withCols(grid(3, 3), {faceGroup("win", 9, {4, 5})}));
    const NodeId each = s.node("poly.inset", src, {{"Group", Value::text("win")}, {"Width", Value::number(0.2)}});
    const NodeId region = s.node("poly.inset", src, {{"Group", Value::text("win")}, {"Width", Value::number(0.2)}, {"Each Face", Value::boolean(false)}, {"Depth", Value::number(-0.3)}});
    const NodeId wide = s.node("poly.inset", src, {{"Group", Value::text("win")}, {"Width", Value::number(0.9)}});
    s.run();
    const ON_Mesh* e = meshOf(s.geom(each));
    CHECK(e && e->FaceCount() == 9 + 8);
    if (e && e->FaceCount() == 9 + 8) {
        const at::Column* in = at::attributesOf(s.geom(each))->find("inset");
        int ok = 0;
        for (int f = 0; f < e->FaceCount(); ++f)
            if (in->flag[size_t(f)]) ok += std::fabs(faceArea(*e, f) - 0.36) < 1e-6 ? 1 : 0;
        CHECK(ok == 2);
        CHECK(inGroup(s.geom(each), "inset_ring") == 8 && inGroup(s.geom(each), "win") == 2);
    }
    const ON_Mesh* r = meshOf(s.geom(region));
    CHECK(r && r->FaceCount() == 9 + 6);
    if (r && r->FaceCount() == 9 + 6) {
        CHECK(std::fabs(r->BoundingBox().m_min.z + 0.3) < 1e-6);
        CHECK(nakedEdges(*r) == 12);
    }
    CHECK(s.error(wide).empty());
    const NodeState* st = s.g.state(wide);
    CHECK(st && !st->warnings.empty() && st->warnings[0].find("centre") != std::string::npos);
}

// Bevel: all twelve edges of a cube (no group: the sharp ones) gives 6 faces, 12 strips and 8 corners, still closed;
// a face group bevels the edges round it (the top's four: 4 strips, no corners); an edge group; a SubD cage.
TEST(nodes_44b_bevel)
{
    S s;
    auto eg = at::makeColumn("rim", at::Domain::Edge, at::AType::Flag, 12);
    const auto cubeG = cube();
    const auto ends = at::elementPoints(*cubeG, at::Domain::Edge);
    int marked = 0;
    for (size_t i = 0; i < ends.size(); ++i) {  // the four top edges
        const ON_3dPoint a = cubeG->Vertex(ends[i][0]), b = cubeG->Vertex(ends[i][1]);
        if (a.z > 0.5 && b.z > 0.5) eg->flag[i] = 1, ++marked;
    }
    CHECK(marked == 4);
    const NodeId src = s.holding(withCols(cubeG, {faceGroup("top", 6, {1}), eg}));
    const NodeId all = s.node("poly.bevel", src, {{"Width", Value::number(0.1)}});
    const NodeId top = s.node("poly.bevel", src, {{"Group", Value::text("top")}, {"Width", Value::number(0.1)}});
    const NodeId rim = s.node("poly.bevel", src, {{"Group", Value::text("rim")}, {"Width", Value::number(0.1)}});
    s.run();
    const ON_Mesh* a = meshOf(s.geom(all));
    CHECK(a);
    if (a) {
        dn::PolyMesh pm = dn::polyFromMesh(*a);
        CHECK(pm.f.size() == 26);
        CHECK(nakedEdges(*a) == 0);
        CHECK(signedVolume(*a) > 0.9 && signedVolume(*a) < 0.99);  // edges and corners cut off
        CHECK(inGroup(s.geom(all), "bevel") > 0);
    }
    for (NodeId id : {top, rim}) {
        const ON_Mesh* m = meshOf(s.geom(id));
        CHECK(m);
        if (m) {
            CHECK(m->FaceCount() == 10);
            CHECK(nakedEdges(*m) == 0);
            const double v = signedVolume(*m);
            // Four prisms of 0.1 × 0.1 / 2 × 1 cut off, mitred at the corners (each overlap 0.1³ / 3 counted once).
            CHECK(std::fabs(v - (1 - 4 * 0.005 + 4 * 0.001 / 3)) < 1e-6);
        }
    }
    const NodeState* st = s.g.state(all);
    CHECK(st && st->outputs.size() > 1 && !st->outputs[1].empty() && *st->outputs[1][0].asInteger() == 12);
    // SubD: the cage edited, still a SubD.
    dn::SubDNet net;
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                             ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    net.pts.assign(c, c + 8);
    net.faces = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    std::shared_ptr<const ON_Geometry> sd(dn::subdOfNet(net).release());
    CHECK(sd);
    if (sd) {
        S t;
        const size_t nf = at::elementCount(*sd, at::Domain::Face);
        const NodeId in = t.holding(withCols(sd, {faceGroup("f", nf, {1})}));
        const NodeId ex = t.node("poly.extrude", in, {{"Group", Value::text("f")}, {"Distance", Value::number(1)}});
        t.run();
        const auto r = t.geom(ex);
        CHECK(r && ON_SubD::Cast(r.get()) && at::elementCount(*r, at::Domain::Face) == 10 && inGroup(r, "sides") == 4);
    }
}

// Bridge: two cubes' facing faces joined into one closed piece; two open loops (edge groups) joined by a band.
TEST(nodes_44b_bridge)
{
    S s;
    ON_Mesh two(*cube(0));
    two.Append(*cube(3));
    auto twoG = std::make_shared<ON_Mesh>(two);
    // Face 3 of the first cube faces +x; face 11 (5 of the second) faces -x.
    const NodeId src = s.holding(withCols(twoG, {faceGroup("a", 12, {3}), faceGroup("b", 12, {11})}));
    const NodeId br = s.node("poly.bridge", src);
    const NodeId bad = s.node("poly.bridge", src, {{"Group B", Value::text("a")}});
    s.run();
    const ON_Mesh* m = meshOf(s.geom(br));
    CHECK(m);
    if (m) {
        CHECK(m->FaceCount() == 14 && nakedEdges(*m) == 0);
        CHECK(std::fabs(signedVolume(*m) - 4.0) < 1e-6);  // 1 + 1 + the 2 long tunnel between
        CHECK(inGroup(s.geom(br), "bridge") == 4);
    }
    CHECK(!s.error(bad).empty());
    // Edge loops: two open squares (single quads) 2 apart, the lower facing down; their borders as edge groups.
    ON_Mesh q(*grid(1, 1, 0));
    { ON_MeshFace& F0 = q.m_F[0]; std::swap(F0.vi[0], F0.vi[3]); std::swap(F0.vi[1], F0.vi[2]); }
    q.Append(*grid(1, 1, 2));
    auto qG = std::make_shared<ON_Mesh>(q);
    const auto ends = at::elementPoints(*qG, at::Domain::Edge);
    auto ea = at::makeColumn("lo", at::Domain::Edge, at::AType::Flag, ends.size());
    auto eb = at::makeColumn("hi", at::Domain::Edge, at::AType::Flag, ends.size());
    for (size_t i = 0; i < ends.size(); ++i) (qG->Vertex(ends[i][0]).z < 1 ? ea : eb)->flag[i] = 1;
    S t;
    const NodeId s2 = t.holding(withCols(qG, {ea, eb}));
    const NodeId band = t.node("poly.bridge", s2, {{"Group A", Value::text("lo")}, {"Group B", Value::text("hi")}});
    t.run();
    const ON_Mesh* bm = meshOf(t.geom(band));
    CHECK(bm && bm->FaceCount() == 6 && nakedEdges(*bm) == 0);
    if (bm) CHECK(std::fabs(std::fabs(signedVolume(*bm)) - 2) < 1e-6 && signedVolume(*bm) > 0);  // a closed 1 × 1 × 2 box facing out
    if (!bm) std::printf("    bridge edges: %s\n", t.error(band).c_str());
}

// Split: a face group detached (two pieces), a cut along an edge group (two pieces), attributes following.
TEST(nodes_44b_split)
{
    S s;
    auto h = at::makeColumn("h", at::Domain::Face, at::AType::Number, 9);
    for (size_t i = 0; i < 9; ++i) h->num[i] = double(i);
    const auto g = grid(3, 3);
    const auto ends = at::elementPoints(*g, at::Domain::Edge);
    auto cut = at::makeColumn("cut", at::Domain::Edge, at::AType::Flag, ends.size());
    for (size_t i = 0; i < ends.size(); ++i) {  // the line x = 1 from y 0 to 3
        const ON_3dPoint a = g->Vertex(ends[i][0]), b = g->Vertex(ends[i][1]);
        if (std::fabs(a.x - 1) < 1e-9 && std::fabs(b.x - 1) < 1e-9) cut->flag[i] = 1;
    }
    const NodeId src = s.holding(withCols(g, {faceGroup("mid", 9, {4}), h, cut}));
    const NodeId det = s.node("poly.split", src, {{"Group", Value::text("mid")}});
    const NodeId cutN = s.node("poly.split", src, {{"Group", Value::text("cut")}});
    s.run();
    const ON_Mesh* d = meshOf(s.geom(det));
    CHECK(d && d->VertexCount() == 16 + 4 && s.count(det, 1) == 2);
    const ON_Mesh* c = meshOf(s.geom(cutN));
    CHECK(c && c->VertexCount() == 16 + 4 && s.count(cutN, 1) == 2);
    if (s.count(cutN, 1) == 2) {
        const auto p0 = s.geom(cutN, 1, 0), p1 = s.geom(cutN, 1, 1);
        const size_t f0 = at::elementCount(*p0, at::Domain::Face), f1 = at::elementCount(*p1, at::Domain::Face);
        CHECK((f0 == 3 && f1 == 6) || (f0 == 6 && f1 == 3));
        const at::Column* hh = at::attributesOf(p0)->find("h");
        CHECK(hh && hh->size() == f0);
    }
}

// Repair: a cube taken apart (each face its own points), one face turned the wrong way, one missing, a duplicate face,
// a degenerate face and a speck far away: all found, counted and fixed into one closed cube facing out.
TEST(nodes_44b_repair)
{
    auto m = std::make_shared<ON_Mesh>(*cube(0, 1, true));
    // Face 2 (front) turned round; face 4 removed (a hole); face 1 again (duplicate); a sliver with a point used twice;
    // a small triangle far away; points moved a little (within the tolerance).
    { ON_MeshFace& F = m->m_F[2]; std::swap(F.vi[1], F.vi[3]); }
    m->m_F.Remove(4);
    m->m_F.Append(m->m_F[1]);
    m->m_V.Append(ON_3fPoint(0.5f, 0.5f, 0.5f));
    m->SetTriangle(m->m_F.Count(), m->m_V.Count() - 1, m->m_V.Count() - 1, 0);
    const int b = m->m_V.Count();
    m->m_V.Append(ON_3fPoint(10, 10, 10));
    m->m_V.Append(ON_3fPoint(10.01f, 10, 10));
    m->m_V.Append(ON_3fPoint(10, 10.01f, 10));
    m->SetTriangle(m->m_F.Count(), b, b + 1, b + 2);
    m->m_V[5].x += 0.0002f;
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    S s;
    auto col = at::makeColumn("tag", at::Domain::Face, at::AType::Integer, size_t(m->FaceCount()));
    for (size_t i = 0; i < col->ints.size(); ++i) col->ints[i] = (long long)i * 10;
    const NodeId src = s.holding(withCols(m, {col}));
    const NodeId rep = s.node("poly.repair", src, {}, "Mesh", "Geometry");
    s.run();
    CHECK(s.error(rep).empty());
    const ON_Mesh* r = meshOf(s.geom(rep));
    CHECK(r);
    if (r) {
        CHECK(r->FaceCount() == 6);
        CHECK(nakedEdges(*r) == 0);
        CHECK(std::fabs(signedVolume(*r) - 1) < 1e-3);
        CHECK(inGroup(s.geom(rep), "filled") == 1);
        const at::Column* t = at::attributesOf(s.geom(rep))->find("tag");
        CHECK(t && t->size() == 6);
    }
    const NodeState* st = s.g.state(rep);
    CHECK(st && st->outputs.size() == 3 && st->outputs[2].size() == 8);
    if (st && st->outputs.size() == 3 && st->outputs[2].size() == 8) {
        auto n = [&](int i) { return *st->outputs[2][size_t(i)].asInteger(); };
        CHECK(n(0) >= 15);  // fused (20 face corners onto 8 points, and the far triangle's points apart)
        CHECK(n(1) == 1);   // degenerate
        CHECK(n(2) == 1);   // duplicate
        CHECK(n(3) == 1);   // the speck
        CHECK(n(4) >= 1);   // turned
        CHECK(n(5) == 1);   // the hole
        std::string report;
        for (const Value& v : st->outputs[1]) report += toText(v) + "\n";
        CHECK(report.find("hole filled") != std::string::npos && report.find("duplicate") != std::string::npos);
    }
    // A sound mesh: nothing to fix.
    S t;
    const NodeId ok = t.node("poly.repair", t.holding(cube()), {}, "Mesh", "Geometry");
    t.run();
    const NodeState* st2 = t.g.state(ok);
    CHECK(st2 && st2->outputs[1].size() == 1 && toText(st2->outputs[1][0]) == "nothing to fix");
}

// Cache to Disk: the first run computes and writes; the same inputs read the file (the inside is not computed); new
// inputs compute again; Clear Cache removes the file and computes again; a damaged file is computed over.
TEST(nodes_44b_cache)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("sf44b_cache_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    ::setenv("DNURBS_NODE_CACHE_DIR", dir.string().c_str(), 1);
    // The file itself: trees of every kind of value, geometry with attributes, read back the same.
    {
        auto c = at::makeColumn("h", at::Domain::Face, at::AType::Number, 9);
        c->num[3] = 7.5;
        std::vector<Tree> trees = {Tree::list({Value::number(1.5), Value::integer(-3), Value::boolean(true), Value::text("窗"), Value::point(ON_3dPoint(1, 2, 3)),
                                               Value::colour(ON_Color(10, 20, 30)), Value::geometry(withCols(grid(3, 3), {c}))})};
        std::string why;
        const std::string path = (dir / "t.sfcache").string();
        CHECK(writeCacheFile(path, "k1", trees, why));
        std::vector<Tree> back;
        CHECK(readCacheFile(path, "k1", back, why) && back.size() == 1 && back[0].branches.size() == 1 && back[0].branches[0].items.size() == 7);
        if (back.size() == 1 && back[0].branches[0].items.size() == 7) {
            const auto& it = back[0].branches[0].items;
            CHECK(*it[0].asNumber() == 1.5 && *it[1].asInteger() == -3 && *it[2].asBoolean() && *it[3].asText() == "窗");
            const auto g = *it[6].asGeometry();
            const at::AttrPtr a = at::attributesOf(g);
            CHECK(a && a->find("h") && a->find("h")->num[3] == 7.5 && ON_Mesh::Cast(g.get()) && ON_Mesh::Cast(g.get())->FaceCount() == 9);
        }
        CHECK(!readCacheFile(path, "k2", back, why) && why.empty());  // another key: a miss, no error
        CHECK(cacheKey("x", trees) == cacheKey("x", trees) && cacheKey("x", trees) != cacheKey("y", trees));
    }
    Graph g;
    const BuildResult b = buildGraph(g, *dn::json::parse(R"({"nodes": [
        {"name": "n", "kind": "number", "set": {"Value": 2}},
        {"name": "c", "kind": "cache", "inside": {
            "nodes": [{"name": "in", "kind": "subnet.in", "port": "X"},
                      {"name": "sq", "kind": "maths.evaluate", "set": {"Expression": "x * x"}},
                      {"name": "out", "kind": "subnet.out", "port": "Y"}],
            "links": ["in.Value -> sq.x", "sq.Result -> out.Value"]}}],
        "links": ["n.Value -> c.X"]})"));
    CHECK(b.ok);
    if (!b.ok) std::printf("    build: %s\n", b.error.c_str());
    const NodeId c = findNamedNode(g, "c"), n = findNamedNode(g, "n");
    CHECK(c && blockOf(*g.node(c)) == Block::Cache);
    EvalContext ctx;
    auto run = [&] {
        Evaluator ev(g);
        ev.runAll(ctx);
    };
    auto status = [&] {
        const NodeState* st = g.state(c);
        return st && st->outputs.size() == 2 && !st->outputs[1].empty() ? toText(st->outputs[1][0]) : std::string("none");
    };
    auto y = [&] {
        const NodeState* st = g.state(c);
        return st && !st->outputs.empty() && !st->outputs[0].empty() ? *convert(st->outputs[0][0], Type::Number)->asNumber() : -1.0;
    };
    run();
    CHECK(y() == 4 && status().rfind("Computed and written", 0) == 0);
    CHECK(fs::exists(cacheFileOf(*g.node(c))));
    g.markAllDirty();
    run();
    CHECK(y() == 4 && status().rfind("Read from", 0) == 0);

    // The file survives the graph: a copy read from text reads it too.
    Graph again;
    CHECK(readGraph(writeGraph(g), again));
    {
        Evaluator ev(again);
        ev.runAll(ctx);
    }
    const NodeState* sa = again.state(c);
    CHECK(sa && toText(sa->outputs[1][0]).rfind("Read from", 0) == 0);
    // New input: computed again.
    g.setValue(n, "Value", {Value::number(3)});
    run();
    CHECK(y() == 9 && status().rfind("Computed", 0) == 0);
    g.markAllDirty();
    run();
    CHECK(y() == 9 && status().rfind("Read from", 0) == 0);
    // Clear Cache: the file goes, computed again.
    CHECK(clearCache(g, c));
    run();
    CHECK(y() == 9 && status().rfind("Computed", 0) == 0);
    // A damaged file: a warning, computed again.
    {
        std::ofstream f(cacheFileOf(*g.node(c)), std::ios::binary | std::ios::trunc);
        f << "junk";
    }
    g.markAllDirty();
    run();
    CHECK(y() == 9 && status().rfind("Computed", 0) == 0);
    // setBlock: a Cache back to a subnet and again.
    CHECK(setBlock(g, c, Block::Subnet) && blockOf(*g.node(c)) == Block::Subnet && setBlock(g, c, Block::Cache));
    fs::remove_all(dir);
    ::unsetenv("DNURBS_NODE_CACHE_DIR");
}

// Batch 43's leftovers: For Each on some groups (in the order named) and by an attribute's value; Split by Value; Delete
// and Split by Group on corner and edge groups; remove() on corners and edges.
TEST(nodes_44b_leftovers)
{
    auto lvl = at::makeColumn("level", at::Domain::Face, at::AType::Integer, 9);
    for (size_t i = 0; i < 9; ++i) lvl->ints[i] = (long long)(i / 3);
    const auto g = withCols(grid(3, 3), {faceGroup("a", 9, {0, 1}), faceGroup("b", 9, {8}), faceGroup("c", 9, {4}), lvl});
    std::string error;
    std::vector<std::string> names;
    auto pieces = forEachPieces(Tree::list({Value::geometry(g)}), "group:c, a", error, &names);
    CHECK(error.empty() && pieces.size() == 2 && names.size() == 2 && names[0] == "c" && names[1] == "a");
    CHECK(forEachPieces(Tree::list({Value::geometry(g)}), "group:zz", error).empty() && error.find("zz") != std::string::npos);
    error.clear();
    names.clear();
    pieces = forEachPieces(Tree::list({Value::geometry(g)}), "value:level", error, &names);
    CHECK(error.empty() && pieces.size() == 3 && names.size() == 3 && names[2] == "2");
    S s;
    const NodeId src = s.holding(g);
    const NodeId split = s.node("attr.split_value", src, {{"Name", Value::text("level")}});
    s.run();
    CHECK(s.count(split, 0) == 3 && s.count(split, 1) == 3);
    // Corner and edge groups: the faces they touch.
    const auto ends = at::elementPoints(*g, at::Domain::Edge);
    auto e = at::makeColumn("e", at::Domain::Edge, at::AType::Flag, ends.size());
    for (size_t i = 0; i < ends.size(); ++i) {  // the edge between faces 4 and 5 (x = 2, y 1..2)
        const ON_3dPoint p = ON_Mesh::Cast(g.get())->Vertex(ends[i][0]), q = ON_Mesh::Cast(g.get())->Vertex(ends[i][1]);
        if (std::fabs(p.x - 2) < 1e-9 && std::fabs(q.x - 2) < 1e-9 && std::min(p.y, q.y) == 1) e->flag[i] = 1;
    }
    auto cn = at::makeColumn("k", at::Domain::Vertex, at::AType::Flag, 36);
    cn->flag[0] = 1;  // face 0's first corner
    S t;
    const NodeId s2 = t.holding(withCols(g, {e, cn}));
    const NodeId delE = t.node("group.delete", s2, {{"Group", Value::text("e")}});
    const NodeId splitK = t.node("group.split", s2, {{"Group", Value::text("k")}});
    t.run();
    CHECK(t.error(delE).empty() && t.geom(delE) && at::elementCount(*t.geom(delE), at::Domain::Face) == 7);
    CHECK(t.geom(splitK, 0) && at::elementCount(*t.geom(splitK, 0), at::Domain::Face) == 1 && at::elementCount(*t.geom(splitK, 1), at::Domain::Face) == 8);
    // remove() on corners: the faces of the corners removed go.
    const auto r = code::run(withCols(grid(3, 3), {}), at::Domain::Vertex, "if i == 0 || i == 35 { remove() }", code::Options{});
    CHECK(r.ok && r.geometry && at::elementCount(*r.geometry, at::Domain::Face) == 7);
    if (!r.ok) std::printf("    remove corners: %s\n", r.error.c_str());
    const auto r2 = code::run(withCols(grid(3, 3), {}), at::Domain::Edge, "if i == 0 { remove() }", code::Options{});
    CHECK(r2.ok && r2.geometry && at::elementCount(*r2.geometry, at::Domain::Face) == 8);
}

// The core edits directly: bevel of one edge across a flat grid (a valence-4 end gets a small corner face), the counts
// of a cut, pieces.
TEST(nodes_44b_core_polyedit)
{
    dn::PolyEdit e;
    e.pm = dn::polyFromMesh(*grid(3, 3));
    e.begin();
    int done = 0;
    std::string why;
    // The inner edge between faces 4 and 5 (x = 2, y = 1 and 2).
    auto at2 = [](const dn::PolyMesh& pm, double x, double y) {
        for (size_t i = 0; i < pm.v.size(); ++i)
            if (pm.v[i].DistanceTo(ON_3dPoint(x, y, 0)) < 1e-9) return int(i);
        return -1;
    };
    CHECK(dn::bevelEdges(e, {dn::edgeKey(at2(e.pm, 2, 1), at2(e.pm, 2, 2))}, 0.1, &done, why) && done == 1);
    const auto* corner = e.flags("corner");
    const auto* strip = e.flags("strip");
    int nc = 0, ns = 0;
    for (size_t f = 0; f < e.pm.f.size(); ++f) nc += (*corner)[f], ns += (*strip)[f];
    CHECK(ns == 1 && nc == 2 && e.pm.f.size() == 12);
    double area = 0;
    for (size_t f = 0; f < e.pm.f.size(); ++f) area += dn::faceAreaOf(e.pm, int(f));
    CHECK(std::fabs(area - 9) < 1e-9);  // flat: nothing lost
    dn::PolyEdit c;
    c.pm = dn::polyFromMesh(*grid(2, 1));
    c.begin();
    int made = 0;
    dn::cutAlongEdges(c, {dn::edgeKey(at2(c.pm, 1, 0), at2(c.pm, 1, 1))}, &made);
    std::vector<int> piece;
    CHECK(made == 2 && dn::facePieces(c.pm, piece) == 2);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44A (docs/commands/nodes_scatter.md): scattering points on surfaces, meshes and volumes, points along curves, and
// Copy to Points (orientation, scale, variants, colour; merged, separate and as block instances, baked as blocks).
// Determinism (the same seed: the same points, bit for bit), density, spacing, attributes carried, speed at 10k.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

#include "core/Document.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/Scatter.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    double ms = 0;
    explicit Run(const std::string& request)
    {
        ctx.model = &model;
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
        Evaluator ev(g);
        const auto t0 = std::chrono::steady_clock::now();
        ev.runAll(ctx);
        ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ok = true;
    }
    NodeId id(const char* name) const { return findNamedNode(g, name); }
    const Data& out(const char* name, const char* port) const
    {
        static const Data none;
        const NodeId n = id(name);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(port) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error(const char* name) const
    {
        const NodeState* s = g.state(id(name));
        return s ? s->error : "no state";
    }
    std::string warnings(const char* name) const
    {
        const NodeState* s = g.state(id(name));
        std::string w;
        if (s)
            for (const auto& x : s->warnings) w += x + " | ";
        return w;
    }
};

bool clean(const Run& r, std::initializer_list<const char*> names)
{
    if (!r.ok) {
        std::printf("    build: %s\n", r.why.c_str());
        return false;
    }
    bool ok = true;
    for (const char* n : names)
        if (!r.error(n).empty()) {
            std::printf("    %s: %s\n", n, r.error(n).c_str());
            ok = false;
        }
    return ok;
}

const ON_PointCloud* cloudOf(const Data& d)
{
    if (d.empty()) return nullptr;
    const auto* g = d.front().asGeometry();
    return g && *g ? ON_PointCloud::Cast(g->get()) : nullptr;
}

const at::Column* column(const Value& v, const char* name)
{
    const auto* g = v.asGeometry();
    if (!g || !*g) return nullptr;
    const at::AttrPtr a = at::attributesOf(*g);
    return a ? a->find(name) : nullptr;
}

bool samePoints(const ON_PointCloud* a, const ON_PointCloud* b)
{
    if (!a || !b || a->m_P.Count() != b->m_P.Count()) return false;
    return std::memcmp(a->m_P.Array(), b->m_P.Array(), sizeof(ON_3dPoint) * size_t(a->m_P.Count())) == 0;
}

double minDistance(const ON_PointCloud& c)
{
    double best = ON_DBL_MAX;
    for (int i = 0; i < c.m_P.Count(); ++i)
        for (int j = i + 1; j < c.m_P.Count(); ++j) best = std::min(best, c.m_P[i].DistanceTo(c.m_P[j]));
    return best;
}

std::string scatterOnBox(int count, int seed, double spacing = 0)
{
    char b[600];
    std::snprintf(b, sizeof b, R"({"nodes": [{"name": "box", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "10,6,4"}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Count": %d, "Seed": %d, "Spacing": %.17g}}],
        "links": ["box.Box -> pts.Geometry"]})",
                  count, seed, spacing);
    return b;
}

}  // namespace

// On a polysurface: on its faces exactly, normals outward, the same seed the same points, another seed others.
TEST(scatter_44a_surface_determinism)
{
    Run a(scatterOnBox(500, 3)), b(scatterOnBox(500, 3)), c(scatterOnBox(500, 4));
    CHECK(clean(a, {"pts"}) && clean(b, {"pts"}) && clean(c, {"pts"}));
    const ON_PointCloud *pa = cloudOf(a.out("pts", "Points")), *pb = cloudOf(b.out("pts", "Points")), *pc = cloudOf(c.out("pts", "Points"));
    CHECK(pa && pb && pc);
    if (!pa || !pb || !pc) return;
    CHECK(pa->m_P.Count() == 500);
    CHECK(samePoints(pa, pb));
    CHECK(!samePoints(pa, pc));
    // The normals are the cloud's own (Element Code's N); face is an attribute.
    CHECK(pa->m_N.Count() == pa->m_P.Count());
    const at::Column* f = column(a.out("pts", "Points").front(), "face");
    CHECK(f && f->type == at::AType::Integer);
    if (!f || pa->m_N.Count() != pa->m_P.Count()) return;
    int onFace = 0, outward = 0;
    std::set<long long> faces;
    for (int i = 0; i < pa->m_P.Count(); ++i) {
        const ON_3dPoint p = pa->m_P[i];
        const double d = std::min({std::fabs(p.x), std::fabs(p.x - 10), std::fabs(p.y), std::fabs(p.y - 6), std::fabs(p.z), std::fabs(p.z - 4)});
        onFace += d < 1e-9;
        const ON_3dVector out = p - ON_3dPoint(5, 3, 2);
        outward += ON_DotProduct(out, pa->m_N[i]) > 0 && std::fabs(pa->m_N[i].Length() - 1) < 1e-9;
        faces.insert(f->ints[size_t(i)]);
    }
    CHECK(onFace == 500);
    CHECK(outward == 500);
    CHECK(faces.size() == 6);
    // By area: the big faces (10 x 6, two of them) get about 60 / 152 of the points.
    int top = 0;
    for (int i = 0; i < pa->m_P.Count(); ++i) top += std::fabs(pa->m_P[i].z - 4) < 1e-9;
    std::printf("    top face %d of 500 (by area about %.0f)\n", top, 500.0 * 60 / 248);
    CHECK(top > 80 && top < 170);
}

// Density from a face attribute: none where it is 0, about four times as many where it is 4 times higher.
TEST(scatter_44a_density)
{
    Run r(R"({"nodes": [{"name": "plate", "kind": "mesh.plane", "set": {"Width": 20, "Height": 10, "Width Count": 20, "Height Count": 10}},
        {"name": "dens", "kind": "attr.code", "set": {"Domain": "face", "Code": "@d = 0\nif x > 0 { @d = 4 }\nif x < -5 { @d = 1 }"}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Count": 4000, "Seed": 7, "Density": "d"}}],
        "links": ["plate.Mesh -> dens.Geometry", "dens.Geometry -> pts.Geometry"]})");
    CHECK(clean(r, {"plate", "dens", "pts"}));
    const ON_PointCloud* c = cloudOf(r.out("pts", "Points"));
    CHECK(c && c->m_P.Count() == 4000);
    if (!c) return;
    int high = 0, low = 0, none = 0;
    for (int i = 0; i < c->m_P.Count(); ++i) {
        const double x = c->m_P[i].x;
        if (x > 1e-9) ++high;
        else if (x < -5 - 1e-9) ++low;
        else if (x > -5 + 1e-9 && x < -1e-9) ++none;
    }
    // high: area 100 x 4 = 400; low: area 50 x 1 = 50.
    std::printf("    density: %d high, %d low, %d where it is 0\n", high, low, none);
    CHECK(none == 0);
    CHECK(high + low == 4000);
    CHECK(low > 4000.0 * 50 / 450 * 0.7 && low < 4000.0 * 50 / 450 * 1.3);
    // The density attribute comes along on the points (a face attribute: the face's value).
    const at::Column* d = column(r.out("pts", "Points").front(), "d");
    CHECK(d && d->domain == at::Domain::Point && d->size() == 4000);
    // Density 0 everywhere: an error that says so; a missing attribute: an error naming it.
    Run z(R"({"nodes": [{"name": "plate", "kind": "mesh.plane"}, {"name": "dens", "kind": "attr.code", "set": {"Domain": "face", "Code": "@d = 0"}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Density": "d"}}, {"name": "pts2", "kind": "scatter.surface", "set": {"Density": "nope"}}],
        "links": ["plate.Mesh -> dens.Geometry", "dens.Geometry -> pts.Geometry", "plate.Mesh -> pts2.Geometry"]})");
    CHECK(z.error("pts").find("0 everywhere") != std::string::npos);
    CHECK(z.error("pts2").find("nope") != std::string::npos);
}

// Minimum spacing: no two points closer; Count 0 fills; deterministic; spacing by density.
TEST(scatter_44a_spacing)
{
    Run a(scatterOnBox(0, 1, 0.6)), b(scatterOnBox(0, 1, 0.6));
    CHECK(clean(a, {"pts"}));
    const ON_PointCloud *pa = cloudOf(a.out("pts", "Points")), *pb = cloudOf(b.out("pts", "Points"));
    CHECK(pa && pb);
    if (!pa || !pb) return;
    const double md = minDistance(*pa);
    std::printf("    spacing 0.6 on a 10 x 6 x 4 box: %d points, closest pair %.4f\n", pa->m_P.Count(), md);
    CHECK(md >= 0.6 - 1e-9);
    CHECK(pa->m_P.Count() > 300);  // 248 area / (0.6^2): a dart-thrown fill keeps well over half of the square packing
    CHECK(samePoints(pa, pb));
    // A count smaller than what fits: exactly that many, still apart.
    Run c(scatterOnBox(100, 1, 0.6));
    const ON_PointCloud* pc = cloudOf(c.out("pts", "Points"));
    CHECK(pc && pc->m_P.Count() == 100 && minDistance(*pc) >= 0.6 - 1e-9);
    // More than fits: as many as fit and a warning.
    Run d(scatterOnBox(100000, 1, 0.6));
    CHECK(d.warnings("pts").find("fit") != std::string::npos);
}

// Inside volumes: a box (polysurface), a closed mesh, an SDF sphere (with depth); spacing.
TEST(scatter_44a_volume)
{
    Run r(R"({"nodes": [{"name": "box", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "4,4,8"}},
        {"name": "mb", "kind": "mesh.box", "set": {"X": 4, "Y": 4, "Z": 8}},
        {"name": "ball", "kind": "sdf.sphere", "set": {"Radius": 3}},
        {"name": "in_box", "kind": "scatter.volume", "set": {"Count": 300, "Seed": 2}},
        {"name": "in_mesh", "kind": "scatter.volume", "set": {"Count": 300, "Seed": 2}},
        {"name": "in_ball", "kind": "scatter.volume", "set": {"Count": 400, "Seed": 5, "Spacing": 0.4}}],
        "links": ["box.Box -> in_box.Volume", "mb.Mesh -> in_mesh.Volume", "ball.SDF -> in_ball.Volume"]})");
    CHECK(clean(r, {"in_box", "in_mesh", "in_ball"}));
    const ON_PointCloud *a = cloudOf(r.out("in_box", "Points")), *m = cloudOf(r.out("in_mesh", "Points")), *s = cloudOf(r.out("in_ball", "Points"));
    CHECK(a && m && s);
    if (!a || !m || !s) return;
    CHECK(a->m_P.Count() == 300 && m->m_P.Count() == 300);
    int inA = 0;
    for (int i = 0; i < a->m_P.Count(); ++i) {
        const ON_3dPoint p = a->m_P[i];
        inA += p.x > 0 && p.x < 4 && p.y > 0 && p.y < 4 && p.z > 0 && p.z < 8;
    }
    CHECK(inA == 300);
    // The mesh box stands on the plane's origin as a corner too: the same box, so the same points (the same seed, the
    // same box: the same candidates, the same inside test answer).
    CHECK(samePoints(a, m));
    CHECK(s->m_P.Count() == 400);
    int inS = 0;
    const at::Column* depth = column(r.out("in_ball", "Points").front(), "depth");
    CHECK(depth && depth->size() == 400);
    for (int i = 0; i < s->m_P.Count(); ++i) {
        const double rr = s->m_P[i].DistanceTo(ON_3dPoint::Origin);
        inS += rr < 3 + 1e-9;
        if (depth) CHECK(std::fabs(depth->num[size_t(i)] - (3 - rr)) < 1e-6);
    }
    CHECK(inS == 400);
    CHECK(minDistance(*s) >= 0.4 - 1e-9);
    // An open surface is refused.
    Run o(R"({"nodes": [{"name": "plate", "kind": "mesh.plane"}, {"name": "v", "kind": "scatter.volume"}], "links": ["plate.Mesh -> v.Volume"]})");
    CHECK(o.error("v").find("open") != std::string::npos);
}

// Attributes on the surface come to the points: a point attribute blended (exact for a linear one on flat faces).
TEST(scatter_44a_attribute_carry)
{
    Run r(R"({"nodes": [{"name": "plate", "kind": "mesh.plane", "set": {"Width": 10, "Height": 10, "Width Count": 4, "Height Count": 4}},
        {"name": "h", "kind": "attr.code", "set": {"Domain": "point", "Code": "@h = 2 * x + y\n@tag:integer = i"}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Count": 300, "Seed": 9}},
        {"name": "show", "kind": "attr.colour", "set": {"Name": "h"}}],
        "links": ["plate.Mesh -> h.Geometry", "h.Geometry -> pts.Geometry", "pts.Points -> show.Geometry"]})");
    CHECK(clean(r, {"h", "pts", "show"}));
    const ON_PointCloud* c = cloudOf(r.out("pts", "Points"));
    const at::Column* h = r.out("pts", "Points").empty() ? nullptr : column(r.out("pts", "Points").front(), "h");
    const at::Column* tag = r.out("pts", "Points").empty() ? nullptr : column(r.out("pts", "Points").front(), "tag");
    CHECK(c && h && tag && h->size() == 300 && tag->type == at::AType::Integer);
    if (!c || !h) return;
    double worst = 0;
    for (int i = 0; i < c->m_P.Count(); ++i) worst = std::max(worst, std::fabs(h->num[size_t(i)] - (2 * c->m_P[i].x + c->m_P[i].y)));
    std::printf("    blended point attribute off by at most %.2e\n", worst);
    CHECK(worst < 1e-9);
    // Colour by Attribute on the cloud: the cloud back with a colour per point.
    const ON_PointCloud* coloured = cloudOf(r.out("show", "Mesh"));
    CHECK(coloured && coloured->m_C.Count() == 300 && coloured->m_P.Count() == 300);
}

// Points along curves: by count and by spacing, frames and t.
TEST(scatter_44a_curve_points)
{
    Run r(R"({"nodes": [{"name": "l", "kind": "crv.line", "set": {"Start": "0,0,0", "End": "10,0,0"}},
        {"name": "c", "kind": "curve.circle.cnr", "set": {"Radius": 5}},
        {"name": "by_count", "kind": "scatter.curve", "set": {"Count": 11}},
        {"name": "by_step", "kind": "scatter.curve", "set": {"Spacing": 2.5}},
        {"name": "ring", "kind": "scatter.curve", "set": {"Count": 8}}],
        "links": ["l.Line -> by_count.Curves", "l.Line -> by_step.Curves", "c.Circle -> ring.Curves"]})");
    CHECK(clean(r, {"by_count", "by_step", "ring"}));
    const ON_PointCloud *a = cloudOf(r.out("by_count", "Points")), *b = cloudOf(r.out("by_step", "Points")), *ring = cloudOf(r.out("ring", "Points"));
    CHECK(a && b && ring);
    if (!a || !b || !ring) return;
    CHECK(a->m_P.Count() == 11 && b->m_P.Count() == 5 && ring->m_P.Count() == 8);
    for (int i = 0; i < a->m_P.Count(); ++i) CHECK(a->m_P[i].DistanceTo(ON_3dPoint(i, 0, 0)) < 1e-9);
    const at::Column *dir = column(r.out("by_count", "Points").front(), "dir"), *t = column(r.out("by_count", "Points").front(), "t");
    CHECK(dir && t && a->m_N.Count() == 11);
    if (dir && t && a->m_N.Count() == 11) {
        CHECK((dir->vec[3] - ON_3dVector::XAxis).Length() < 1e-9 && (ON_3dVector(a->m_N[3]) - ON_3dVector::ZAxis).Length() < 1e-9);
        CHECK(std::fabs(t->num[5] - 0.5) < 1e-9);
    }
    // A closed curve: no point twice at the seam; evenly round (45 degrees apart).
    CHECK(ring->m_P[0].DistanceTo(ring->m_P[1]) > 3.8 && ring->m_P[0].DistanceTo(ring->m_P[7]) > 3.8);
}

// Copy to Points: frames from N and dir, rotation, scale, variants, colour; merged mesh attributes.
TEST(scatter_44a_copy_merge)
{
    Run r(R"({"nodes": [{"name": "l", "kind": "crv.line", "set": {"Start": "0,0,0", "End": "0,30,0"}},
        {"name": "pts", "kind": "scatter.curve", "set": {"Count": 4}},
        {"name": "attrs", "kind": "attr.code", "set": {"Domain": "point", "Code": "@variant:integer = i % 2\n@rot = 90 * (i == 3)\n@scale = 1 + i\n@colour:colour = vec(1, 0, 0)\n"}},
        {"name": "fin", "kind": "mesh.box", "set": {"X": 1, "Y": 0.1, "Z": 2}},
        {"name": "post", "kind": "mesh.box", "set": {"X": 0.2, "Y": 0.2, "Z": 3, "Z Count": 3}},
        {"name": "copies", "kind": "scatter.copy"}],
        "links": ["l.Line -> pts.Curves", "pts.Points -> attrs.Geometry", "fin.Mesh -> copies.Geometry", "post.Mesh -> copies.Geometry",
                  "attrs.Geometry -> copies.Points"]})");
    CHECK(clean(r, {"pts", "attrs", "copies"}));
    const Data& g = r.out("copies", "Geometry");
    CHECK(g.size() == 1);  // auto with meshes: one merged mesh
    const auto* m = g.empty() ? nullptr : ON_Mesh::Cast(g.front().asGeometry()->get());
    CHECK(m != nullptr);
    if (!m) return;
    // fin: 1 x 1 x 1 cells (6 faces); post: 3 cells up (14 faces). Copies 0, 2 fins, 1, 3 posts.
    const ON_Mesh* fin = ON_Mesh::Cast(r.out("fin", "Mesh").front().asGeometry()->get());
    const ON_Mesh* post = ON_Mesh::Cast(r.out("post", "Mesh").front().asGeometry()->get());
    CHECK(m->FaceCount() == 2 * fin->FaceCount() + 2 * post->FaceCount());
    const at::Column *copy = column(g.front(), "copy"), *variant = column(g.front(), "variant"), *t = column(g.front(), "t");
    CHECK(copy && variant && t && copy->domain == at::Domain::Face && t->domain == at::Domain::Face);
    if (copy && variant && t) {
        CHECK(copy->ints.front() == 0 && copy->ints.back() == 3);
        CHECK(variant->ints.front() == 0 && variant->ints.back() == 1);
        CHECK(std::fabs(t->num.back() - 1) < 1e-9);
    }
    CHECK(m->m_C.Count() == m->VertexCount() && m->m_C[0] == ON_Color(255, 0, 0));
    // Frames: along the line +Y, up Z. Copy 0 (scale 1, a fin) at the origin: its 1 unit X side lies along Y.
    const Data& planes = r.out("copies", "Planes");
    CHECK(planes.size() == 4);
    if (planes.size() == 4) {
        const ON_Plane p0 = *planes[0].asPlane(), p3 = *planes[3].asPlane();
        CHECK((p0.xaxis - ON_3dVector::YAxis).Length() < 1e-9 && (p0.zaxis - ON_3dVector::ZAxis).Length() < 1e-9);
        // Copy 3 turned 90 degrees about its Z: its X is now -X of the world.
        CHECK((p3.xaxis + ON_3dVector::XAxis).Length() < 1e-9);
        CHECK(p3.origin.DistanceTo(ON_3dPoint(0, 30, 0)) < 1e-9);
    }
    ON_BoundingBox bb = m->BoundingBox();
    // Copy 2 (fin, scale 3): 3 long along Y from y = 20; copy 3 (post, scale 4): 12 high.
    CHECK(std::fabs(bb.m_max.z - 12) < 1e-6);
}

// Separate copies and block instances: counts, whole attributes carried, definitions, bake as blocks.
TEST(scatter_44a_copy_instances_bake)
{
    const char* req = R"({"nodes": [{"name": "site", "kind": "mesh.plane", "set": {"Width": 40, "Height": 40, "Width Count": 4, "Height Count": 4}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Count": 60, "Seed": 4, "Spacing": 2}},
        {"name": "kind", "kind": "attr.random", "set": {"Name": "variant", "Type": "integer", "Min": 0, "Max": 1, "Seed": 3}},
        {"name": "tree", "kind": "sf.sphere", "set": {"Radius": 1}},
        {"name": "person", "kind": "sf.box_2pt", "set": {"A": "-0.2,-0.2,0", "B": "0.2,0.2,1.7"}},
        {"name": "inst", "kind": "scatter.copy", "set": {"Mode": "instances", "Block Name": "Site Thing"}},
        {"name": "sep", "kind": "scatter.copy", "set": {"Mode": "separate"}}],
        "links": ["site.Mesh -> pts.Geometry", "pts.Points -> kind.Geometry", "tree.Sphere -> inst.Geometry", "person.Box -> inst.Geometry",
                  "kind.Geometry -> inst.Points", "tree.Sphere -> sep.Geometry", "person.Box -> sep.Geometry", "kind.Geometry -> sep.Points"]})";
    Run r(req);
    CHECK(clean(r, {"pts", "kind", "inst", "sep"}));
    const Data &inst = r.out("inst", "Geometry"), &defs = r.out("inst", "Definitions"), &sep = r.out("sep", "Geometry");
    CHECK(inst.size() == 60 && sep.size() == 60 && defs.size() == 2);
    int refs = 0, breps = 0;
    for (const Value& v : inst) refs += ON_InstanceRef::Cast(v.asGeometry()->get()) != nullptr;
    for (const Value& v : sep) breps += ON_Brep::Cast(v.asGeometry()->get()) != nullptr;
    CHECK(refs == 60 && breps == 60);
    // Whole attributes: copy, variant and the point's own (variant, N, face).
    if (inst.size() == 60) {
        const at::Column *c = column(inst[17], "copy"), *v = column(inst[17], "variant"), *n = column(inst[17], "face");
        CHECK(c && c->domain == at::Domain::Detail && c->ints[0] == 17 && v && n);
        const auto* ref = ON_InstanceRef::Cast(inst[17].asGeometry()->get());
        const auto* d0 = model::contentOf(defs[0]);
        const auto* d1 = model::contentOf(defs[1]);
        CHECK(d0 && d1 && d0->field("name") == "Site Thing 1" && d1->field("name") == "Site Thing 2");
        if (ref && d0 && d1 && v) {
            const auto* d = v->ints[0] == 0 ? d0 : d1;
            CHECK(ON_UuidFromString(d->field("id").c_str()) == ref->m_instance_definition_uuid);
        }
    }
    // The preview draws them from the node's own definitions.
    std::vector<std::shared_ptr<const ON_Geometry>> results;
    for (const Value& v : inst) results.push_back(*v.asGeometry());
    for (const Value& v : defs) results.push_back(*v.asGeometry());
    std::vector<scatter::InstanceDraw> draw;
    CHECK(scatter::instancePreview(results, nullptr, draw));
    size_t faces = 0;
    for (const auto& d : draw) faces += d.mesh->faces.size();
    CHECK(faces > 60);
    // Bake: two block definitions and 60 instances in the model, in one undo step.
    dn::Document doc;
    const auto ids = bake(r.g, {r.id("inst")}, doc);
    CHECK(ids.size() == 60);
    CHECK(doc.blocks().size() == 2);
    int placed = 0;
    for (const auto id : ids)
        if (const auto* o = doc.find(id); o && ON_InstanceRef::Cast(o->geometry.get()))
            placed += doc.block(ON_InstanceRef::Cast(o->geometry.get())->m_instance_definition_uuid) != nullptr;
    CHECK(placed == 60);
    // Baked again into a model that already has the blocks (another id): the instances follow the model's blocks.
    dn::Document other;
    dn::BlockDefinition old;
    ON_CreateUuid(old.id);
    old.name = "Site Thing 1";
    dn::BlockMember mem;
    mem.object.geometry = std::make_shared<ON_Point>(ON_3dPoint::Origin);
    old.members.push_back(mem);
    other.setBlock(old);
    const auto ids2 = bake(r.g, {r.id("inst")}, other);
    int follow = 0;
    for (const auto id : ids2)
        if (const auto* o = other.find(id))
            if (const auto* rr = ON_InstanceRef::Cast(o->geometry.get())) follow += other.block(rr->m_instance_definition_uuid) != nullptr;
    CHECK(ids2.size() == 60 && follow == 60 && other.blocks().size() == 2);
    // Baking the separate copies gives 60 polysurfaces, no blocks.
    dn::Document third;
    CHECK(bake(r.g, {r.id("sep")}, third).size() == 60 && third.blocks().empty());
}

// Planes and plain points as places; Orient upright (fins standing on a facade, turned by an attribute).
TEST(scatter_44a_copy_orient)
{
    Run r(R"({"nodes": [{"name": "wall", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "10,0.3,6"}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Count": 40, "Seed": 1}},
        {"name": "front", "kind": "attr.code", "set": {"Domain": "point", "Code": "@south:group = dot(@N, vec(0, -1, 0)) > 0.99"}},
        {"name": "keep", "kind": "group.delete", "set": {"Group": "south", "Invert": true}},
        {"name": "fin", "kind": "mesh.box", "set": {"X": 0.5, "Y": 0.05, "Z": 1}},
        {"name": "up", "kind": "scatter.copy", "set": {"Orient": "upright"}},
        {"name": "flat", "kind": "scatter.copy", "set": {"Orient": "normal", "Mode": "separate"}}],
        "links": ["wall.Box -> pts.Geometry", "pts.Points -> front.Geometry", "front.Geometry -> keep.Geometry", "fin.Mesh -> up.Geometry",
                  "keep.Geometry -> up.Points", "fin.Mesh -> flat.Geometry", "keep.Geometry -> flat.Points"]})");
    CHECK(clean(r, {"pts", "front", "keep", "up", "flat"}));
    const Data& planes = r.out("up", "Planes");
    CHECK(!planes.empty());
    for (const Value& v : planes) {
        const ON_Plane& p = *v.asPlane();
        CHECK((p.zaxis - ON_3dVector::ZAxis).Length() < 1e-9);       // standing up
        CHECK((p.xaxis + ON_3dVector::YAxis).Length() < 1e-9);       // facing out of the south face
        CHECK(std::fabs(p.origin.y) < 1e-9);
    }
    for (const Value& v : r.out("flat", "Planes")) CHECK((v.asPlane()->zaxis + ON_3dVector::YAxis).Length() < 1e-9);  // Z on N
    // Plain points and planes as places.
    Run q(R"({"nodes": [{"name": "b", "kind": "mesh.box", "set": {"X": 1, "Y": 1, "Z": 1}},
        {"name": "c", "kind": "scatter.copy", "set": {"Points": ["1,2,3", "4,5,6"]}}], "links": ["b.Mesh -> c.Geometry"]})");
    CHECK(clean(q, {"c"}));
    CHECK(q.out("c", "Count").size() == 1 && *q.out("c", "Count").front().asInteger() == 2);
    // Errors that say what to do.
    Run e(R"({"nodes": [{"name": "b", "kind": "mesh.box"}, {"name": "c", "kind": "scatter.copy", "set": {"Points": ["0,0,0"], "Orient": "sideways"}}],
        "links": ["b.Mesh -> c.Geometry"]})");
    CHECK(e.error("c").find("upright") != std::string::npos);
}

// Speed: 10k points on a surface, 10k copies merged and as instances (printed; generous limits).
TEST(scatter_44a_speed_10k)
{
    auto timed = [](const char* mode, const char* geo) {
        char b[1400];
        std::snprintf(b, sizeof b, R"({"nodes": [{"name": "site", "kind": "sf.sphere", "set": {"Radius": 50}},
            {"name": "pts", "kind": "scatter.surface", "set": {"Count": 10000, "Seed": 1}},
            {"name": "tree", "kind": "%s"},
            {"name": "copies", "kind": "scatter.copy", "set": {"Mode": "%s"}}],
            "links": ["site.Sphere -> pts.Geometry", "pts.Points -> copies.Points", "tree.%s -> copies.Geometry"]})",
                      geo, mode, std::strcmp(geo, "mesh.box") == 0 ? "Mesh" : "Box");
        return std::string(b);
    };
    Run m(timed("merge", "mesh.box"));
    CHECK(clean(m, {"pts", "copies"}));
    const NodeState* ps = m.g.state(m.id("pts"));
    const NodeState* cs = m.g.state(m.id("copies"));
    Run i(timed("instances", "sf.box_2pt"));
    CHECK(clean(i, {"pts", "copies"}));
    const NodeState* is = i.g.state(i.id("copies"));
    CHECK(i.out("copies", "Geometry").size() == 10000);
    // Drawing them: the preview's meshes for 10k block instances.
    std::vector<std::shared_ptr<const ON_Geometry>> results;
    for (const char* port : {"Geometry", "Definitions"})
        for (const Value& v : i.out("copies", port)) results.push_back(*v.asGeometry());
    std::vector<scatter::InstanceDraw> draw;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(scatter::instancePreview(results, nullptr, draw));
    const double drawMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    size_t verts = 0;
    for (const auto& d : draw) verts += d.mesh->vertices.size();
    std::printf("    preview of 10k instances: %zu points in %.1f ms\n", verts, drawMs);
    CHECK(verts > 0);
    Run s(R"({"nodes": [{"name": "site", "kind": "sf.sphere", "set": {"Radius": 50}},
        {"name": "pts", "kind": "scatter.surface", "set": {"Count": 10000, "Seed": 1, "Spacing": 0.5}}], "links": ["site.Sphere -> pts.Geometry"]})");
    const NodeState* ss = s.g.state(s.id("pts"));
    std::printf("    10k points on a sphere %.1f ms (spacing 0.5: %.1f ms); 10k copies merged %.1f ms, as instances %.1f ms (whole graphs %.0f / %.0f ms)\n",
                ps ? ps->ms : -1, ss ? ss->ms : -1, cs ? cs->ms : -1, is ? is->ms : -1, m.ms, i.ms);
    CHECK(m.ms < testing::loadScaled(20000) && i.ms < testing::loadScaled(20000));
}

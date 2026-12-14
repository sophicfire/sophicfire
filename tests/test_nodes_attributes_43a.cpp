// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43A (docs/commands/nodes_attributes.md): attributes and groups on geometry values. Storage (shared columns, copy
// on write, nothing for geometry without them), the nodes, attributes following transforms, subdivision and booleans
// on each kind of geometry, groups, the 3dm round trip through Bake and Pick from Model, and old graphs untouched.
#include <cmath>
#include <filesystem>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {

// A flat grid of nx × ny quads in the XY plane, 1 apart.
std::shared_ptr<ON_Mesh> grid(int nx, int ny)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m->m_V.Append(ON_3fPoint(float(i), float(j), 0));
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

std::shared_ptr<ON_Brep> box(double x0, double y0, double z0, double s)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0),         ON_3dPoint(x0 + s, y0, z0),         ON_3dPoint(x0 + s, y0 + s, z0),
                             ON_3dPoint(x0, y0 + s, z0),     ON_3dPoint(x0, y0, z0 + s),         ON_3dPoint(x0 + s, y0, z0 + s),
                             ON_3dPoint(x0 + s, y0 + s, z0 + s), ON_3dPoint(x0, y0 + s, z0 + s)};
    return std::shared_ptr<ON_Brep>(ON_BrepBox(c));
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
    const Value* first(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        if (!s || s->outputs.size() <= o || s->outputs[o].empty()) return nullptr;
        return &s->outputs[o][0];
    }
    at::AttrPtr attrs(NodeId id, size_t o = 0)
    {
        const Value* v = first(id, o);
        return v ? at::attributesOf(*v) : nullptr;
    }
    const ON_Geometry* geom(NodeId id, size_t o = 0)
    {
        const Value* v = first(id, o);
        const auto* p = v ? v->asGeometry() : nullptr;
        return p ? p->get() : nullptr;
    }
    std::string error(NodeId id)
    {
        const NodeState* s = g.state(id);
        return s ? s->error : "no state";
    }
};

Value txt(const char* s) { return Value::text(s); }

}  // namespace

TEST(nodes_43a_storage_shared_columns)
{
    const long before = at::liveAttributeSets();
    {
        std::shared_ptr<const ON_Geometry> m = grid(2, 2);
        CHECK(!at::attributesOf(m));  // plain geometry: none
        auto a = std::make_shared<at::Attributes>();
        auto c1 = at::makeColumn("h", at::Domain::Point, at::AType::Number, 9);
        auto c2 = at::makeColumn("t", at::Domain::Face, at::AType::Text, 4);
        a = a->with(c1)->with(c2);
        CHECK(at::liveAttributeSets() > before);
        const auto withA = at::withAttributes(m, a);
        CHECK(withA.get() == m.get());  // the same ON_Geometry, no copy
        CHECK(at::attributesOf(withA) == a);
        CHECK(at::bareGeometry(withA) == m);
        // Changing one column copies that column only.
        auto c3 = std::make_shared<at::Column>(*c1);
        c3->num[0] = 5;
        auto b = a->with(c3);
        CHECK(b->columns.size() == 2);
        CHECK(b->find("t") == c2.get());
        CHECK(b->find("h") != c1.get() && b->find("h")->num[0] == 5 && c1->num[0] == 0);
        // Setting attributes on an attributed pointer does not stack holders.
        const auto again = at::withAttributes(withA, b);
        CHECK(at::bareGeometry(again) == m && at::attributesOf(again) == b);
        CHECK(!at::attributesOf(at::withAttributes(again, nullptr)));
        CHECK(at::elementCount(*m, at::Domain::Point) == 9 && at::elementCount(*m, at::Domain::Face) == 4 &&
              at::elementCount(*m, at::Domain::Vertex) == 16 && at::elementCount(*m, at::Domain::Edge) == 12 &&
              at::elementCount(*m, at::Domain::Detail) == 1);
    }
    CHECK(at::liveAttributeSets() == before);  // all freed
}

TEST(nodes_43a_set_get_follow_transform)
{
    S s;
    const NodeId src = s.holding(grid(3, 3));
    const NodeId set = s.node("attr.expr", src, {{"Name", txt("h")}, {"Domain", txt("point")}, {"Expression", txt("x + 10*y")}});
    const NodeId mv = s.node("xf.move", set, {{"Motion", Value::vector(ON_3dVector(0, 0, 5))}});
    const NodeId get = s.node("attr.get", mv, {{"Name", txt("h")}});
    s.run();
    CHECK(s.error(set).empty() && s.error(mv).empty() && s.error(get).empty());
    const NodeState* gs = s.g.state(get);
    CHECK(gs && gs->outputs[0].size() == 16);
    if (gs && gs->outputs[0].size() == 16) {
        CHECK(std::abs(*gs->outputs[0][5].asNumber() - 11) < 1e-12);  // point (1,1)
        CHECK(std::abs(*gs->outputs[0][15].asNumber() - 33) < 1e-12);
    }
    // Moved: a new mesh with the same elements shares the very same columns (copy on write: nothing copied).
    CHECK(s.geom(mv) != s.geom(set));
    CHECK(s.attrs(mv) == s.attrs(set));
    const NodeState* ms = s.g.state(mv);
    CHECK(ms && ms->notes.empty() && ms->warnings.empty());
    if (ms)
        for (const auto& w : ms->notes) std::printf("    note: %s\n", w.c_str());
    // Vectors from three expressions; integers; set from a list (a data tree written as an attribute).
    const NodeId vec = s.node("attr.expr", src, {{"Name", txt("n")}, {"Type", txt("vector")}, {"Expression", txt("nx; ny; nz")}, {"Domain", txt("face")}});
    const NodeId lst = s.g.add("attr.set");
    s.g.setValue(lst, "Name", {txt("k")});
    s.g.setValue(lst, "Domain", {txt("face")});
    s.g.setValue(lst, "Type", {txt("integer")});
    s.g.setValue(lst, "Values", {Value::integer(1), Value::integer(2), Value::integer(3)});
    CHECK(s.g.connect(vec, "Geometry", lst, "Geometry"));
    s.run();
    const auto a = s.attrs(lst);
    CHECK(a && a->find("n") && a->find("k"));
    if (a && a->find("n") && a->find("k")) {
        CHECK(a->find("n")->vec[4].z == 1);
        CHECK(a->find("k")->ints[0] == 1 && a->find("k")->ints[2] == 3 && a->find("k")->ints[8] == 3);  // the last repeats
    }
    CHECK(!s.g.state(lst)->warnings.empty());  // 3 values for 9 faces is said
}

TEST(nodes_43a_mesh_subdivide_by_nearest)
{
    S s;
    const NodeId src = s.holding(grid(2, 2));
    const NodeId set = s.node("attr.expr", src, {{"Name", txt("h")}, {"Expression", txt("x")}});
    const NodeId grp = s.node("group.box", set, {{"Group", txt("left")}, {"Domain", txt("face")}});
    const NodeId boxNode = s.holding(box(-0.5, -0.5, -1, 1.4));
    CHECK(s.g.connect(boxNode, "Geometry", grp, "Box"));
    const NodeId sub = s.node("mesh.quad_split", grp, {}, "Mesh");
    s.run();
    CHECK(s.error(sub).empty());
    const ON_Mesh* m = ON_Mesh::Cast(s.geom(sub));
    const auto a = s.attrs(sub);
    CHECK(m && a);
    if (!m || !a) return;
    CHECK(m->VertexCount() > 9);
    const at::Column* h = a->find("h");
    CHECK(h && h->size() == size_t(m->VertexCount()));
    // Every new point took the value of the nearest old point: x rounded to a whole number.
    bool ok = true;
    for (int i = 0; h && i < m->VertexCount(); ++i)
        if (std::abs(h->num[size_t(i)] - std::round(h->num[size_t(i)])) > 1e-9) ok = false;
    CHECK(ok);
    const at::Column* left = a->find("left");
    CHECK(left && left->domain == at::Domain::Face && left->size() == size_t(m->FaceCount()));
    CHECK(!s.g.state(sub)->notes.empty());  // "carried over from the nearest ..."
}

TEST(nodes_43a_subd_and_brep_and_curve_and_cloud)
{
    S s;
    // SubD: face attribute through Move (shared) and Subdivide (nearest).
    const NodeId src = s.holding(grid(2, 2));
    const NodeId toSubd = s.node("subd.from_mesh", src, {}, "Mesh");
    const NodeId set = s.node("attr.expr", toSubd, {{"Name", txt("f")}, {"Domain", txt("face")}, {"Expression", txt("i")}}, "Geometry", "SubD");
    const NodeId mv = s.node("xf.move", set);
    const NodeId sub = s.node("subd.subdivide", mv, {}, "SubD");
    s.run();
    CHECK(s.error(set).empty() && s.error(sub).empty());
    CHECK(s.attrs(mv) == s.attrs(set));
    const auto sa = s.attrs(sub, 0);
    CHECK(sa && sa->find("f") && sa->find("f")->size() == at::elementCount(*s.geom(sub), at::Domain::Face));

    // Brep: two boxes with a face attribute, unioned: the result's faces have it.
    const NodeId b1 = s.holding(box(0, 0, 0, 2));
    const NodeId b2 = s.holding(box(1, 1, 1, 2));
    const NodeId s1 = s.node("attr.set", b1, {{"Name", txt("which")}, {"Domain", txt("face")}, {"Values", Value::number(1)}});
    const NodeId s2 = s.node("attr.set", b2, {{"Name", txt("which")}, {"Domain", txt("face")}, {"Values", Value::number(2)}});
    const NodeId un = s.g.add("x.solid_union");
    CHECK(s.g.addLink(s1, "Geometry", un, "Solids"));
    CHECK(s.g.addLink(s2, "Geometry", un, "Solids"));
    s.run();
    CHECK(s.error(un).empty());
    const auto ua = s.attrs(un);
    const ON_Geometry* ug = s.geom(un);
    CHECK(ua && ug && ua->find("which"));
    if (ua && ug && ua->find("which")) {
        const at::Column* w = ua->find("which");
        CHECK(w->size() == at::elementCount(*ug, at::Domain::Face));
        bool ones = false, twos = false;
        for (double v : w->num) ones = ones || v == 1, twos = twos || v == 2;
        CHECK(ones && twos);
    }

    // Curve: control point attribute through Rotate.
    auto crv = std::make_shared<ON_NurbsCurve>(3, false, 4, 5);
    for (int i = 0; i < 5; ++i) crv->SetCV(i, ON_3dPoint(i, i % 2, 0));
    crv->MakeClampedUniformKnotVector();
    const NodeId c = s.holding(crv);
    const NodeId cs = s.node("attr.expr", c, {{"Name", txt("w")}, {"Expression", txt("i*2")}});
    const NodeId rot = s.node("xf.rotate", cs);
    const NodeId cg = s.node("attr.get", rot, {{"Name", txt("w")}});
    s.run();
    CHECK(s.error(rot).empty() && s.g.state(cg)->outputs[0].size() == 5);
    CHECK(s.attrs(rot) == s.attrs(cs));

    // Point cloud.
    auto pc = std::make_shared<ON_PointCloud>();
    for (int i = 0; i < 20; ++i) pc->AppendPoint(ON_3dPoint(i, 0, 0));
    const NodeId p = s.holding(pc);
    const NodeId pr = s.node("attr.random", p, {{"Name", txt("r")}, {"Seed", Value::integer(3)}});
    const NodeId pb = s.node("attr.blur", pr, {{"Name", txt("r")}, {"Iterations", Value::integer(3)}});
    s.run();
    CHECK(s.error(pr).empty() && s.error(pb).empty());
    const auto ra = s.attrs(pr), ba = s.attrs(pb);
    CHECK(ra && ba && ra->find("r")->size() == 20 && ba->find("r")->size() == 20);
    if (ra && ba) {
        auto spread = [](const at::Column* col) {
            double lo = 1e9, hi = -1e9;
            for (double v : col->num) lo = std::min(lo, v), hi = std::max(hi, v);
            return hi - lo;
        };
        CHECK(spread(ba->find("r")) < spread(ra->find("r")));  // smoothed
        CHECK(ba->find("r") != ra->find("r"));
    }
}

TEST(nodes_43a_promote)
{
    S s;
    const NodeId src = s.holding(grid(2, 1));  // 6 points, 2 faces
    const NodeId set = s.node("attr.expr", src, {{"Name", txt("h")}, {"Expression", txt("x")}});
    const NodeId toFace = s.node("attr.promote", set, {{"Name", txt("h")}, {"Domain", txt("face")}, {"Mode", txt("mean")}, {"New Name", txt("hf")}});
    const NodeId toWhole = s.node("attr.promote", toFace, {{"Name", txt("h")}, {"Domain", txt("whole")}, {"Mode", txt("sum")}});
    const NodeId back = s.node("attr.promote", toWhole, {{"Name", txt("hf")}, {"Domain", txt("point")}, {"Mode", txt("max")}});
    s.run();
    const auto a = s.attrs(back);
    CHECK(a);
    if (!a) return;
    const at::Column* hf = a->find("hf");
    const at::Column* h = a->find("h");
    CHECK(hf && hf->domain == at::Domain::Point && hf->size() == 6);
    CHECK(h && h->domain == at::Domain::Detail && std::abs(h->num[0] - 6) < 1e-12);  // 0+1+2+0+1+2
    if (hf) CHECK(std::abs(hf->num[1] - 1.5) < 1e-12 && std::abs(hf->num[0] - 0.5) < 1e-12);  // point 1 is on both faces: max(0.5, 1.5)
}

TEST(nodes_43a_groups)
{
    S s;
    const NodeId src = s.holding(grid(4, 4));  // 16 faces
    const NodeId a = s.node("group.expr", src, {{"Group", txt("a")}, {"Domain", txt("face")}, {"Expression", txt("x < 2")}});
    const NodeId b = s.node("group.expr", a, {{"Group", txt("b")}, {"Domain", txt("face")}, {"Expression", txt("y < 2")}});
    const NodeId u = s.node("group.combine", b, {{"A", txt("a")}, {"B", txt("b")}, {"Operation", txt("union")}, {"Result", txt("u")}});
    const NodeId i = s.node("group.combine", u, {{"A", txt("a")}, {"B", txt("b")}, {"Operation", txt("intersect")}, {"Result", txt("i")}});
    const NodeId d = s.node("group.combine", i, {{"A", txt("a")}, {"B", txt("b")}, {"Operation", txt("difference")}, {"Result", txt("d")}});
    const NodeId grow = s.node("group.grow", d, {{"Group", txt("i")}, {"Steps", Value::integer(1)}, {"Result", txt("ig")}});
    const NodeId shrink = s.node("group.grow", grow, {{"Group", txt("u")}, {"Steps", Value::integer(-1)}, {"Result", txt("us")}});
    const NodeId bnd = s.node("group.boundary", shrink, {{"Group", txt("edge")}, {"Domain", txt("face")}});
    const NodeId del = s.node("group.delete", bnd, {{"Group", txt("i")}});
    const NodeId split = s.node("group.split", bnd, {{"Group", txt("a")}});
    const NodeId names = s.node("attr.names", bnd);
    s.run();
    auto count = [&](NodeId id) {
        const NodeState* st = s.g.state(id);
        return st && st->outputs.size() > 1 && !st->outputs[1].empty() ? *st->outputs[1][0].asInteger() : -1;
    };
    CHECK(count(a) == 8 && count(b) == 8);
    CHECK(count(u) == 12 && count(i) == 4 && count(d) == 4);
    CHECK(count(grow) == 8);  // the 2×2 corner grown by the faces sharing an edge with it: 3×3 less its far corner
    CHECK(count(bnd) == 12);  // the outer ring of a 4×4 grid
    CHECK(count(shrink) >= 0 && count(shrink) < 12);
    const ON_Mesh* dm = ON_Mesh::Cast(s.geom(del));
    CHECK(dm && dm->FaceCount() == 12);
    // What is left keeps its attributes, exactly (kept elements are where they were).
    const auto da = s.attrs(del);
    CHECK(da && da->find("a") && da->find("a")->size() == 12 && da->find("i") && da->find("i")->size() == 12);
    if (da && da->find("i")) CHECK(std::count(da->find("i")->flag.begin(), da->find("i")->flag.end(), 1) == 0);
    const ON_Mesh* in = ON_Mesh::Cast(s.geom(split, 0));
    const ON_Mesh* outside = ON_Mesh::Cast(s.geom(split, 1));
    CHECK(in && outside && in->FaceCount() == 8 && outside->FaceCount() == 8);
    CHECK(s.g.state(names)->outputs[0].size() == 8);  // a b u i d ig us edge
    // Combining groups of two domains is refused with words.
    const NodeId pg = s.node("group.expr", bnd, {{"Group", txt("p")}, {"Domain", txt("point")}, {"Expression", txt("1")}});
    const NodeId bad = s.node("group.combine", pg, {{"A", txt("a")}, {"B", txt("p")}});
    s.run();
    CHECK(!s.error(bad).empty());
    // Colour by group: a coloured preview mesh.
    const NodeId col = s.node("group.colour", bnd, {{"Groups", txt("a, edge")}});
    s.run();
    const ON_Mesh* cm = ON_Mesh::Cast(s.geom(col));
    CHECK(cm && cm->HasVertexColors());
}

TEST(nodes_43a_bake_3dm_round_trip)
{
    S s;
    const NodeId src = s.holding(grid(2, 2));
    const NodeId set = s.node("attr.expr", src, {{"Name", txt("h")}, {"Expression", txt("x + y")}});
    const NodeId t = s.node("attr.set", set, {{"Name", txt("tag")}, {"Domain", txt("face")}, {"Type", txt("text")}, {"Values", txt("窗")}});
    const NodeId grp = s.node("group.normal", t, {{"Group", txt("up")}});
    s.run();
    const auto before = s.attrs(grp);
    CHECK(before && before->columns.size() == 3);
    const auto ids = bake(s.g, {grp}, s.model);
    CHECK(ids.size() == 1);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_43a_attrs.3dm").string();
    std::string why;
    CHECK(dn::write3dm(s.model, path, &why));
    S r;
    CHECK(dn::read3dm(r.model, path, &why));
    std::filesystem::remove(path);
    CHECK(r.model.objects().size() == 1);
    if (r.model.objects().empty()) return;
    const NodeId pick = r.g.add("model.pick");
    std::vector<std::string> refs;
    char u[64];
    ON_UuidToString(r.model.objects().front().uuid, u);
    refs.push_back(std::string("{") + u + "}");
    r.g.setRefs(pick, refs);
    const NodeId get = r.node("attr.get", pick, {{"Name", txt("h")}});
    r.run();
    const auto back = r.attrs(pick);
    CHECK(back && back->columns.size() == 3);
    if (!back || !before) return;
    for (const auto& c : before->columns) {
        const at::Column* d = back->find(c->name);
        CHECK(d && d->domain == c->domain && d->type == c->type && d->size() == c->size());
        if (d)
            for (size_t i = 0; i < c->size(); ++i) CHECK(toText(d->value(i)) == toText(c->value(i)));
    }
    CHECK(r.g.state(get)->outputs[0].size() == 9);
    // The text form alone, too.
    const auto again = at::fromFileText(at::toFileText(*before));
    CHECK(again && again->columns.size() == 3 && again->find("tag")->txt[0] == "窗");
}

TEST(nodes_43a_errors_said)
{
    S s;
    const NodeId c = s.holding(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    const NodeId f = s.node("attr.set", c, {{"Domain", txt("face")}});
    const NodeId g = s.node("attr.get", c, {{"Name", txt("nope")}});
    const NodeId e = s.node("attr.expr", c, {{"Expression", txt("x +* 2")}});
    s.run();
    CHECK(!s.error(f).empty() && !s.error(g).empty() && !s.error(e).empty());
    CHECK(s.error(e).find("Element 0") != std::string::npos);
}

TEST(nodes_43a_old_graphs_make_no_attributes)
{
    // A graph without attribute nodes leaves no attribute sets behind, so the evaluator never looks for any (the
    // results of old graphs are compared byte for byte with node_bench.py's digest; see 43A 做完).
    const long before = at::liveAttributeSets();
    S s;
    const NodeId src = s.holding(grid(3, 3));
    const NodeId mv = s.node("xf.move", src);
    const NodeId sub = s.node("mesh.catmull_clark", mv, {}, "Mesh");
    s.run();
    CHECK(s.error(sub).empty());
    CHECK(!s.attrs(sub) && !s.attrs(mv));
    CHECK(at::liveAttributeSets() == before);
}

TEST(nodes_43a_timing_250k_points)
{
    // 500 × 500 quads (251 001 points): what an attribute costs (printed for the card's report; loose limits only).
    S s;
    const NodeId src = s.holding(grid(500, 500));
    const NodeId set = s.node("attr.random", src, {{"Name", txt("r")}});
    const NodeId expr = s.node("attr.expr", set, {{"Name", txt("h")}, {"Expression", txt("x*0.5 + r")}});
    const NodeId mv = s.node("xf.move", expr);
    const NodeId grp = s.node("group.normal", mv, {{"Group", txt("up")}});
    s.run();
    auto ms = [&](NodeId id) { return s.g.state(id) ? s.g.state(id)->ms : -1.0; };
    std::printf("    250k points: random %.1f ms, expression %.1f ms, move (columns shared) %.1f ms, group by normal %.1f ms\n", ms(set), ms(expr),
                ms(mv), ms(grp));
    CHECK(s.error(expr).empty() && s.error(grp).empty());
    CHECK(s.attrs(mv) == s.attrs(expr));
    CHECK(ms(set) < 5000 && ms(expr) < 20000);
}

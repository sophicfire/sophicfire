// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43B (docs/commands/nodes_code.md): the per-element code. The language (locals, vectors, if, loops, attributes),
// neighbours and nearby points, deleting and making elements, parallel runs equal to one thread bit for bit, the limits
// (loop rounds, time, Stop, new elements), errors naming the line, the element and the attribute, card 43A's expressions
// compiled once (same values as the Expression parser), the nodes, Element Python, and the time for a million points.
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <random>
#include <thread>

#include "core/nodes/Attributes.h"
#include "core/nodes/ElementCode.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Expression.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;
namespace cd = dn::nodes::code;

namespace {

std::shared_ptr<ON_Mesh> grid(int nx, int ny, bool wave = false)
{
    auto m = std::make_shared<ON_Mesh>();
    m->m_V.Reserve((nx + 1) * (ny + 1));
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m->m_V.Append(ON_3fPoint(float(i), float(j), wave ? float(std::sin(i * 0.3) * std::cos(j * 0.2)) : 0.f));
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

std::shared_ptr<ON_PointCloud> cloud(int n, unsigned seed = 7)
{
    auto pc = std::make_shared<ON_PointCloud>();
    std::mt19937 r(seed);
    std::uniform_real_distribution<double> u(0, 10);
    for (int i = 0; i < n; ++i) pc->AppendPoint(ON_3dPoint(u(r), u(r), u(r)));
    return pc;
}

const at::Column* col(const cd::Result& r, const char* name)
{
    at::AttrPtr a = at::attributesOf(r.geometry);
    return a ? a->find(name) : nullptr;
}

cd::Result run1(std::shared_ptr<const ON_Geometry> g, const char* code, at::Domain d = at::Domain::Point, int threads = 0)
{
    cd::Options o;
    o.threads = threads;
    return cd::run(g, d, code, o);
}

bool sameColumn(const at::Column& a, const at::Column& b)
{
    if (a.type != b.type || a.size() != b.size()) return false;
    switch (a.type) {
    case at::AType::Number: return std::memcmp(a.num.data(), b.num.data(), a.num.size() * sizeof(double)) == 0;
    case at::AType::Integer: return a.ints == b.ints;
    case at::AType::Flag: return a.flag == b.flag;
    case at::AType::Vector: return std::memcmp(a.vec.data(), b.vec.data(), a.vec.size() * sizeof(ON_3dVector)) == 0;
    case at::AType::Colour:
        for (size_t i = 0; i < a.size(); ++i)
            if (a.col[i] != b.col[i]) return false;
        return true;
    case at::AType::Text: return a.txt == b.txt;
    }
    return false;
}

}  // namespace

TEST(nodes_43b_language_basics)
{
    auto m = grid(4, 3);  // 20 points, 12 faces
    // locals, vectors, components, if / elif / else, compound assignment, functions
    const char* code = R"(
# a comment
v = P * 2          // a vector
v.z = 5
s = 0
for k in 0..4 { s += k }      # 0+1+2+3
if x < 1 { @band = 1 } elif x < 3 { @band = 2 } else { @band = 3 }
@v = v
@s = s
@f = fit(x, 0, 4, 10, 20)
@c = clamp(x - 1, 0, 2) + lerp(0, 10, 0.5)
@w = if(y > 1, 7, 8)
@m = max(x, y, 2.5) + min(1, 2)
@len = length(vec(3, 4, 0))
@d = dot(vec(1, 2, 3), vec(1, 1, 1)) + distance(P, P)
@cr = cross(vec(1, 0, 0), vec(0, 1, 0))
@pw = 2^3^2
@neg = -2^2
@ok = x > 1 and not y > 1
)";
    const cd::Result r = run1(m, code);
    CHECK(r.ok);
    if (!r.ok) std::printf("    %s\n", r.error.c_str());
    if (!r.ok) return;
    const at::Column* band = col(r, "band");
    CHECK(band && band->num[0] == 1 && band->num[1] == 2 && band->num[3] == 3 && band->num[4] == 3);
    const at::Column* v = col(r, "v");
    CHECK(v && v->type == at::AType::Vector && v->vec[6].x == 2 && v->vec[6].y == 2 && v->vec[6].z == 5);
    CHECK(col(r, "s")->num[7] == 6);
    CHECK(col(r, "f")->num[2] == 15);
    CHECK(col(r, "c")->num[0] == 5 && col(r, "c")->num[4] == 7);
    CHECK(col(r, "w")->num[0] == 8 && col(r, "w")->num[19] == 7);
    CHECK(col(r, "m")->num[0] == 3.5 && col(r, "m")->num[19] == 5);
    CHECK(col(r, "len")->num[3] == 5 && col(r, "d")->num[0] == 6);
    CHECK(col(r, "cr")->vec[0].z == 1);
    CHECK(col(r, "pw")->num[0] == 512 && col(r, "neg")->num[0] == -4);
    CHECK(col(r, "ok")->num[2] == 1 && col(r, "ok")->num[1] == 0);
    // the input geometry is not changed and its columns are not touched
    CHECK(!at::attributesOf(m));
    // types: integer, group, colour; while, break, continue
    const cd::Result t = run1(m, R"(
@k:integer = i * 1.6
@up:group = y >= 2
@col:colour = vec(1, 0.5, 0)
j = 0; n2 = 0
while 1 { j += 1; if j > 10 { break }; if j % 2 == 0 { continue }; n2 += 1 }
@odd = n2
)");
    CHECK(t.ok);
    if (!t.ok) std::printf("    %s\n", t.error.c_str());
    if (t.ok) {
        CHECK(col(t, "k")->type == at::AType::Integer && col(t, "k")->ints[3] == 5);
        CHECK(col(t, "up")->isGroup() && !col(t, "up")->flag[0] && col(t, "up")->flag[19]);
        CHECK(col(t, "col")->col[0] == ON_Color(255, 128, 0));
        CHECK(col(t, "odd")->num[0] == 5);
    }
}

TEST(nodes_43b_attributes_read_write_and_domains)
{
    auto m = grid(4, 3);
    const cd::Result a = run1(m, "@h = P.z + x");
    CHECK(a.ok);
    // reading another element's value: @h[j]; reading points from faces through `for j in points`
    const cd::Result f = run1(a.geometry, R"(
s = 0
for j in points { s += @h[j] }
@mean = s / 4
@area_ok = nfaces() == 12 and npoints() == 20
)",
                              at::Domain::Face);
    CHECK(f.ok);
    if (!f.ok) std::printf("    %s\n", f.error.c_str());
    if (f.ok) {
        CHECK(col(f, "mean")->domain == at::Domain::Face && std::abs(col(f, "mean")->num[0] - 0.5) < 1e-12);
        CHECK(col(f, "area_ok")->num[5] == 1);
        CHECK(col(f, "h"));  // the point attribute still there
    }
    // the whole: once; may write any element; detail attributes read everywhere
    const cd::Result w = run1(a.geometry, R"(
t = 0
for j in 0..npoints() { t += @h[j]; @k:point[j] = j * 2 }
@total = t
)",
                              at::Domain::Detail);
    CHECK(w.ok);
    if (!w.ok) std::printf("    %s\n", w.error.c_str());
    if (w.ok) {
        CHECK(col(w, "total")->domain == at::Domain::Detail && col(w, "total")->num[0] == 40);
        CHECK(col(w, "k")->domain == at::Domain::Point && col(w, "k")->num[19] == 38);
        const cd::Result back = run1(w.geometry, "@share = @h / @total");
        CHECK(back.ok && std::abs(col(back, "share")->num[4] - 0.1) < 1e-12);
    }
    // existing columns written: the input's column is copied, never changed
    at::AttrPtr before = at::attributesOf(a.geometry);
    const cd::Result b = run1(a.geometry, "@h += 100");
    CHECK(b.ok && col(b, "h")->num[1] == 101 && before->find("h")->num[1] == 1);
    // other columns shared, not copied
    const cd::Result c = run1(b.geometry, "@z2 = 1");
    CHECK(c.ok && at::attributesOf(c.geometry)->findPtr("h") == at::attributesOf(b.geometry)->findPtr("h"));
    // moving points; normals read
    const cd::Result mv = run1(m, "@P = P + N * 2 + vec(0, 0, x)");
    CHECK(mv.ok);
    if (mv.ok) {
        const ON_Mesh* mm = ON_Mesh::Cast(mv.geometry.get());
        CHECK(mm && std::abs(mm->Vertex(3).z - 5) < 1e-6);
    }
    // a curve's control points
    auto crv = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0));
    const cd::Result cv = run1(crv, "@P.z = i * 3");
    CHECK(cv.ok);
    if (cv.ok) {
        ON_BoundingBox bb;
        cv.geometry->GetBoundingBox(bb);
        CHECK(std::abs(bb.m_max.z - 3) < 1e-9);
    }
}

TEST(nodes_43b_neighbours_and_near)
{
    auto m = grid(4, 3);
    const cd::Result r = run1(m, R"(
k = 0
for j in neighbours { k += 1 }
@deg = k
@deg2 = neighbourcount()
fc = 0
for f in faces { fc += 1 }
@faces = fc
)");
    CHECK(r.ok);
    if (!r.ok) std::printf("    %s\n", r.error.c_str());
    if (r.ok) {
        CHECK(col(r, "deg")->num[0] == 2 && col(r, "deg")->num[6] == 4 && col(r, "deg")->num[1] == 3);

        for (size_t i = 0; i < 20; ++i) CHECK(col(r, "deg")->num[i] == col(r, "deg2")->num[i]);
        CHECK(col(r, "faces")->num[0] == 1 && col(r, "faces")->num[6] == 4);
    }
    // nearby points by the spatial index, against counting them all
    auto pc = cloud(3000);
    const cd::Result near = run1(pc, "c = 0\nfor j in near(1.0, 100000) { c += 1 }\n@c = c");
    CHECK(near.ok);
    if (near.ok) {
        bool same = true;
        for (int i = 0; i < 3000; i += 97) {
            int c = 0;
            for (int j = 0; j < 3000; ++j)
                if (j != i && pc->m_P[i].DistanceTo(pc->m_P[j]) <= 1.0) ++c;
            same = same && col(near, "c")->num[size_t(i)] == c;
        }
        CHECK(same);
    }
    // the k-d tree's k nearest are the sort's
    at::NearestPoints np(std::vector<ON_3dPoint>(pc->m_P.Array(), pc->m_P.Array() + 3000));
    bool ok = true;
    for (int i = 0; i < 3000; i += 131) {
        std::vector<std::pair<double, int>> all;
        for (int j = 0; j < 3000; ++j) all.emplace_back(pc->m_P[i].DistanceToSquared(pc->m_P[j]), j);
        std::sort(all.begin(), all.end());
        const auto got = np.nearestK(pc->m_P[i], 7);
        for (size_t k = 0; k < 7; ++k) ok = ok && got[k] == all[k].second;
    }
    CHECK(ok);
}

TEST(nodes_43b_delete_and_make)
{
    auto m = grid(4, 3);
    const cd::Result h = run1(m, "@h = x");
    const cd::Result del = run1(h.geometry, "if x < 2 { remove() }", at::Domain::Point);
    CHECK(del.ok);
    if (del.ok) {
        const ON_Mesh* mm = ON_Mesh::Cast(del.geometry.get());
        CHECK(mm && mm->VertexCount() == 12 && mm->FaceCount() == 6 && del.removed == 8);
        bool exact = true;  // kept points keep their values exactly
        for (int v = 0; v < mm->VertexCount(); ++v) exact = exact && col(del, "h")->num[size_t(v)] == mm->Vertex(v).x;
        CHECK(exact);
    }
    const cd::Result delf = run1(m, "@f = i\nif i % 2 == 0 { remove() }", at::Domain::Face);
    CHECK(delf.ok && ON_Mesh::Cast(delf.geometry.get())->FaceCount() == 6 && col(delf, "f")->num[0] == 1);
    // new points on a cloud: each point makes one above it, carrying its values
    auto pc = cloud(500);
    const cd::Result add = run1(pc, "@id = i\naddpoint(P + vec(0, 0, 100))");
    CHECK(add.ok);
    if (add.ok) {
        const ON_PointCloud* out = ON_PointCloud::Cast(add.geometry.get());
        CHECK(out && out->PointCount() == 1000 && add.added == 500);
        CHECK(col(add, "id")->num[500] == 0 && col(add, "id")->num[999] == 499);
        CHECK(std::abs(out->m_P[500].z - pc->m_P[0].z - 100) < 1e-9);
    }
    // a face per face: a little pyramid tip on each quad from its own new point (handles)
    const cd::Result tip = run1(m, R"(
t = addpoint(P + vec(0, 0, 1))
for j in points { }
addface(0, 1, t)
)",
                                at::Domain::Face);
    CHECK(tip.ok);
    if (!tip.ok) std::printf("    %s\n", tip.error.c_str());
    if (tip.ok) {
        const ON_Mesh* mm = ON_Mesh::Cast(tip.geometry.get());
        CHECK(mm && mm->VertexCount() == 32 && mm->FaceCount() == 24);
        CHECK(mm && mm->m_F[12].vi[2] == 20 && mm->m_F[23].vi[2] == 31);
    }
    // the whole makes a triangle from scratch on a mesh
    const cd::Result tri = run1(m, "a = addpoint(vec(0,0,9)); b = addpoint(vec(1,0,9)); c = addpoint(vec(0,1,9))\naddface(a, b, c)", at::Domain::Detail);
    CHECK(tri.ok && ON_Mesh::Cast(tri.geometry.get())->FaceCount() == 13);
    // other geometry: deleting faces of a box
    ON_3dPoint c8[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    std::shared_ptr<ON_Brep> box(ON_BrepBox(c8));
    const cd::Result open = run1(box, "if nz > 0.5 { remove() }", at::Domain::Face);
    CHECK(open.ok && ON_Brep::Cast(open.geometry.get()) && ON_Brep::Cast(open.geometry.get())->m_F.Count() == 5);
}

TEST(nodes_43b_parallel_equals_serial)
{
    auto m = grid(400, 300, true);  // 120 701 points
    const char* code = R"(
r = rand(7)
q = noise(P * 0.13)
s = 0
for j in neighbours { s += @P[j].z }
@avg = s / max(1, neighbourcount())
@jit = P + vec(rand(1) - 0.5, rand(2) - 0.5, 0) * 0.1
@r = r + q
@up:group = nz > 0.95
if r < 0.1 { remove() }
if r > 0.95 { addpoint(P + vec(0, 0, 1)) }
)";
    const cd::Result one = run1(m, code, at::Domain::Point, 1);
    const cd::Result many = run1(m, code, at::Domain::Point, 8);
    CHECK(one.ok && many.ok);
    if (!one.ok || !many.ok) return;
    const ON_Mesh* a = ON_Mesh::Cast(one.geometry.get());
    const ON_Mesh* b = ON_Mesh::Cast(many.geometry.get());
    CHECK(a && b && a->VertexCount() == b->VertexCount() && a->FaceCount() == b->FaceCount());
    CHECK(a->VertexCount() > 100000 && one.removed > 10000 && one.added > 4000);
    CHECK(std::memcmp(a->m_V.Array(), b->m_V.Array(), sizeof(ON_3fPoint) * size_t(a->VertexCount())) == 0);
    CHECK(std::memcmp(a->m_F.Array(), b->m_F.Array(), sizeof(ON_MeshFace) * size_t(a->FaceCount())) == 0);
    for (const char* name : {"avg", "jit", "r", "up"}) CHECK(col(one, name) && col(many, name) && sameColumn(*col(one, name), *col(many, name)));
    // card 43A's expressions too
    std::vector<double> e1, e8;
    std::string why;
    cd::Options o1, o8;
    o1.threads = 1, o8.threads = 8;
    CHECK(cd::expressionPerElement(m, at::Domain::Face, "sin(x) * cos(y) + nz ^ 2", e1, why, o1));
    CHECK(cd::expressionPerElement(m, at::Domain::Face, "sin(x) * cos(y) + nz ^ 2", e8, why, o8));
    CHECK(e1.size() == 120000 && std::memcmp(e1.data(), e8.data(), e1.size() * sizeof(double)) == 0);
}

TEST(nodes_43b_limits_and_stop)
{
    auto m = grid(100, 100);
    cd::Options o;
    o.maxLoopRounds = 1000;
    cd::Result r = cd::run(m, at::Domain::Point, "k = 0\nwhile 1 { k += 1 }", o);
    CHECK(!r.ok && r.error.find("line 2, point 0") != std::string::npos && r.error.find("more than 1000") != std::string::npos);
    // the time limit
    cd::Options t;
    t.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    t.maxLoopRounds = 1000000000000ll;  // the time limit, not the rounds limit, must stop it (10 million rounds can take under 150 ms)
    const testing::Stopwatch clock;
    r = cd::run(m, at::Domain::Point, "k = 0\nwhile k < 1000000000000 { k += 1 }\n@k = k", t);
    CHECK(!r.ok && r.stopped);
    CHECK(clock.wall() < 0.15 + clock.limit(2.85));  // card 75D: the deadline is wall time; how soon it notices stretches with the load
    // Stop
    std::atomic<bool> cancel{true};
    cd::Options c;
    c.cancel = &cancel;
    r = cd::run(m, at::Domain::Point, "@h = 1", c);
    CHECK(!r.ok && r.stopped && r.error == "stopped");
    // new elements
    cd::Options n;
    n.maxNewElements = 100;
    r = cd::run(m, at::Domain::Point, "addpoint(P)", n);
    CHECK(!r.ok && r.error.find("limit of 100") != std::string::npos);
}

TEST(nodes_43b_errors_say_where)
{
    auto m = grid(4, 3);
    auto err = [&](const char* code, at::Domain d = at::Domain::Point) {
        const cd::Result r = run1(m, code, d);
        return r.ok ? std::string("(ran)") : r.error;
    };
    auto has = [](const std::string& s, const char* w) {
        const bool ok = s.find(w) != std::string::npos;
        if (!ok) std::printf("    \"%s\" lacks \"%s\"\n", s.c_str(), w);
        return ok;
    };
    CHECK(has(err("@h = 1\n@g = x +* 2"), "line 2, column"));
    CHECK(has(err("@h = foo + 1"), "unknown name foo"));
    CHECK(has(err("@h = frob(1)"), "unknown function frob"));
    CHECK(has(err("@h = @nothere + 1"), "no attribute @nothere"));
    CHECK(has(err("@h = 1\n\n@q = @h[i + 30]"), "line 3, point 0: @h[30]: there are 20 point elements"));
    CHECK(has(err("@h = 1 / (i - 7) * 0 + sqrt(-1) * (i == 3)"), "line 1, point 0: @h was given NaN"));
    CHECK(has(err("@h[3] = 1"), "writes only that element's values"));
    CHECK(has(err("v = P\nv = 3"), "v holds a vector"));
    CHECK(has(err("@h = vec(1,2,3)\n@h = 2"), "is vector"));
    CHECK(has(err("x = 3"), "x is given"));
    CHECK(has(err("if x > 1 { @h = 1 "), "a '}' is missing"));
    CHECK(has(err("for j in 0 { }"), "a range is written a..b"));
    CHECK(has(err("@h = P + 1"), "cannot add a number to a vector"));
    CHECK(has(err("@P = vec(0,0,1)", at::Domain::Face), "@P (where a point is) is written only by code run on points"));
    CHECK(has(err("remove()", at::Domain::Detail), "remove() deletes the point, face, corner or edge"));  // card 44B: corners and edges take their faces
    CHECK(has(err("break"), "inside a loop"));
    const cd::Result h = run1(m, "@h = x");
    const cd::Result fr = cd::run(h.geometry, at::Domain::Face, "@q = @h");
    CHECK(!fr.ok && has(fr.error, "@h is on the point elements and this code runs on each face"));
    CHECK(cd::check(m, at::Domain::Point, "@h = x").empty());
    // the 43A error form for expressions
    std::vector<double> out;
    std::string why;
    CHECK(!cd::expressionPerElement(m, at::Domain::Point, "x +* 2", out, why) && has(why, "Element 0"));
}

TEST(nodes_43b_expressions_as_before)
{
    // Card 43A's expressions, compiled once now, give what the Expression parser gave element by element.
    auto m = grid(30, 20, true);
    std::shared_ptr<const ON_Geometry> g = m;
    const cd::Result a = run1(m, "@h = x * 0.5\n@v = vec(x, y, 1)\n@g:group = x > 3\n@c:colour = vec(0.2, 0.4, 0.6)");
    CHECK(a.ok);
    const char* exprs[] = {"z", "x*0.5 + h", "if(x > 3, sin(y), cos(y)) + v_y", "-2^2 + 3 % 2 + pi + e", "max(x, y, 2) - min(1, nz)", "g + c", "x == y or x != 3 and not y < 2",
                           "atan2(y, x) + log10(1 + x) + exp(-y) + abs(-x) + floor(x / 3) + ceil(y / 4) + round(x / 7) + rad(x) + deg(nz) + sqrt(y) + pow(x, 0.5)"};
    const auto pos = at::elementPositions(*m, at::Domain::Point);
    const auto nrm = at::elementNormals(*m, at::Domain::Point);
    const at::AttrPtr attrs = at::attributesOf(a.geometry);
    for (const char* e : exprs) {
        std::vector<double> got;
        std::string why;
        CHECK(cd::expressionPerElement(a.geometry, at::Domain::Point, e, got, why));
        bool same = got.size() == pos.size();
        for (size_t i = 0; same && i < pos.size(); ++i) {
            std::map<std::string, double> v{{"i", double(i)}, {"n", double(pos.size())}, {"x", pos[i].x}, {"y", pos[i].y}, {"z", pos[i].z},
                                            {"nx", nrm[i].x}, {"ny", nrm[i].y}, {"nz", nrm[i].z}};
            for (const at::ColumnPtr& c : attrs->columns)
                if (c->type == at::AType::Vector) v[c->name + "_x"] = c->vec[i].x, v[c->name + "_y"] = c->vec[i].y, v[c->name + "_z"] = c->vec[i].z;
                else v[c->name] = c->numberAt(i);
            const auto want = evaluateExpression(e, v);
            same = want && (*want == got[i] || (std::isnan(*want) && std::isnan(got[i])));
            if (!same) std::printf("    %s at %zu: %.17g vs %.17g\n", e, i, want ? *want : -1.0, got[i]);
        }
        CHECK(same);
    }
}

TEST(nodes_43b_nodes_in_a_graph)
{
    Graph g;
    EvalContext ctx;
    const NodeId src = g.add("geometry");
    g.setValue(src, "Geometry", {Value::geometry(grid(10, 10))});
    const NodeId code = g.add("attr.code");
    g.setValue(code, "Code", {Value::text("@h = P.x * A + B")});
    g.setValue(code, "A", {Value::number(2)});
    g.setValue(code, "B", {Value::number(1)});
    std::string why;
    CHECK(g.connect(src, "Geometry", code, "Geometry", &why));
    const NodeId bad = g.add("attr.code");
    g.setValue(bad, "Code", {Value::text("@h = nope")});
    CHECK(g.connect(src, "Geometry", bad, "Geometry", &why));
    Evaluator ev(g);
    ev.runAll(ctx);
    const NodeState* s = g.state(code);
    CHECK(s && s->error.empty() && !s->outputs.empty() && !s->outputs[0].empty());
    if (s && !s->outputs.empty() && !s->outputs[0].empty()) {
        at::AttrPtr a = at::attributesOf(s->outputs[0][0]);
        CHECK(a && a->find("h") && a->find("h")->num[3] == 7);
    }
    const NodeState* sb = g.state(bad);
    CHECK(sb && sb->error.find("line 1, column 6: unknown name nope") != std::string::npos);
}

TEST(nodes_43b_element_python)
{
    if (pythonExecutable().empty()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    Graph g;
    EvalContext ctx;
    const NodeId src = g.add("geometry");
    g.setValue(src, "Geometry", {Value::geometry(grid(10, 10))});
    const NodeId py = g.add("attr.python");
    g.setValue(py, "Code", {Value::text("attr['h'] = [p[0] * A for p in P]\nattr['up'] = [bool(p[1] > 5) for p in P]\ntypes['c'] = 'colour'\nattr['c'] = (1.0, 0.0, 0.0)\n"
                                        "remove = [j for j in range(n) if P[j][0] > 9.5]\nprint('done', n)")});
    g.setValue(py, "A", {Value::number(3)});
    std::string why;
    CHECK(g.connect(src, "Geometry", py, "Geometry", &why));
    // code through a wire is refused
    const NodeId txt = g.add("text");
    const NodeId wired = g.add("attr.python");
    CHECK(g.connect(src, "Geometry", wired, "Geometry", &why));
    g.setValue(txt, "Value", {Value::text("attr['h'] = [0] * n")});
    const bool linked = g.connect(txt, "Value", wired, "Code", &why);
    const NodeId err = g.add("attr.python");
    g.setValue(err, "Code", {Value::text("x = 1\ny = undefined_name + 1\n")});
    CHECK(g.connect(src, "Geometry", err, "Geometry", &why));
    Evaluator ev(g);
    ev.runAll(ctx);
    const NodeState* s = g.state(py);
    CHECK(s && s->error.empty());
    if (s && !s->error.empty()) std::printf("    %s\n", s->error.c_str());
    if (s && s->error.empty() && !s->outputs[0].empty()) {
        at::AttrPtr a = at::attributesOf(s->outputs[0][0]);
        const ON_Mesh* m = ON_Mesh::Cast(s->outputs[0][0].asGeometry()->get());
        CHECK(m && m->VertexCount() == 110);  // the column x = 10 gone
        CHECK(a && a->find("h") && a->find("h")->num[3] == 9 && a->find("h")->num[10] == 0);
        CHECK(a && a->find("up") && a->find("up")->type == at::AType::Flag);
        CHECK(a && a->find("c") && a->find("c")->col[5] == ON_Color(255, 0, 0));
        CHECK(!s->outputs[1].empty() && s->outputs[1][0].asText() && s->outputs[1][0].asText()->find("done 121") != std::string::npos);
    }
    if (linked) {
        const NodeState* w = g.state(wired);
        CHECK(w && w->error.find("not code coming through a wire") != std::string::npos);
    }
    const NodeState* e = g.state(err);
    CHECK(e && e->error.find("line 2: NameError") != std::string::npos);
    if (e) std::printf("    python error: %s\n", e->error.c_str());
}

TEST(nodes_43b_timing_million_points)
{
    // 1000 × 1000 quads: 1 002 001 points. Setting one attribute (printed for the card's report; loose limits only).
    auto m = grid(1000, 1000);
    std::shared_ptr<const ON_Geometry> g = m;
    auto time = [&](const char* code, int threads, at::Domain d = at::Domain::Point) {
        cd::Options o;
        o.threads = threads;
        const auto t0 = std::chrono::steady_clock::now();
        const cd::Result r = cd::run(g, d, code, o);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.ok);
        return ms;
    };
    time("@h = 1", 0);  // warm (the mesh's net and positions)
    const double one = time("@h = P.z * 2 + x", 1), all = time("@h = P.z * 2 + x", 0);
    const double heavy1 = time("s = 0\nfor j in neighbours { s += @P[j].z }\n@h = s + noise(P * 0.1) + rand(3)", 1);
    const double heavyN = time("s = 0\nfor j in neighbours { s += @P[j].z }\n@h = s + noise(P * 0.1) + rand(3)", 0);
    const double moveN = time("@P = P + vec(0, 0, sin(x * 0.1))", 0);
    std::vector<double> out;
    std::string why;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(cd::expressionPerElement(g, at::Domain::Point, "x*0.5 + y", out, why));
    const double expr = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    1,002,001 points: @h = P.z * 2 + x  %.0f ms on 1 thread, %.0f ms on all (%u); with neighbours + noise + rand %.0f / %.0f ms; "
                "moving every point %.0f ms; a 43A expression %.0f ms\n",
                one, all, std::thread::hardware_concurrency(), heavy1, heavyN, moveN, expr);
    CHECK(all < 20000 && heavyN < 60000);
}

TEST(nodes_43b_doc_examples)
{
    // The examples in docs/commands/nodes_code.md, section 4, as written there.
    struct Ex {
        const char* code;
        at::Domain d;
        bool cloud;
    };
    const Ex ex[] = {
        {"t = fit(P.z, bbmin().z, bbmax().z, 0, 1)\n@Cd:colour = lerp(vec(0.1, 0.3, 1), vec(1, 0.2, 0.1), t)\n", at::Domain::Point, false},
        {"@P = P + vec(rand(1) - 0.5, rand(2) - 0.5, rand(3) - 0.5) * A\n", at::Domain::Point, false},
        {"@roof:group = nz > 0.7\n@wall:group = abs(nz) < 0.3\n@floor:group = nz < -0.7\n", at::Domain::Face, false},
        {"@open = fit(@sun, 2, 8, 0.7, 0.3)\n@type:integer = if(@sun < 3, 2, if(@sun < 6, 1, 0))\n@small_window:group = @sun > 6\n", at::Domain::Face, false},
        {"d = distance(P, vec(A, B, C))\n@scale = clamp(1 - d / 20, 0.2, 1)\n", at::Domain::Point, false},
        {"s = @h\nk = 1\nfor j in neighbours {\n    s += @h[j]\n    k += 1\n}\n@h_smooth = s / k\n", at::Domain::Point, false},
        {"if rand(5) < 0.3 and abs(nz) < 0.5 {\n    remove()\n}\n", at::Domain::Face, false},
        {"t = addpoint(P + N * A)\nfirst = -1\nprev = -1\nfor j in points {\n    if prev >= 0 { addface(prev, j, t) } else { first = j }\n    prev = j\n}\naddface(prev, first, t)\nremove()\n",
         at::Domain::Face, false},
        {"@floor:integer = floor((P.z - bbmin().z) / 3.5)\n@ground:group = @floor == 0\n", at::Domain::Point, false},
        {"c = 0\nfor j in near(2.0, 100) { c += 1 }\n@density = c\n@dense:group = c > 10\n", at::Domain::Point, true},
        {"k = 0\nfor j in 0..npoints() {\n    if @P[j].z > A { k += 1 }\n}\n@above = k\n@share = k / npoints()\n", at::Domain::Detail, false},
        {"@P = vec(P.x, P.y, noise(P * B) * A)\n", at::Domain::Point, false},
    };
    auto m = grid(10, 8, true);
    const cd::Result prep = run1(m, "@h = x * y");
    const cd::Result prepF = run1(prep.geometry, "@sun = fract(i * 0.37) * 10", at::Domain::Face);
    CHECK(prep.ok && prepF.ok);
    cd::Options o;
    o.params[0] = 2, o.params[1] = 0.3, o.params[2] = 1;
    int k = 0;
    for (const Ex& e : ex) {
        ++k;
        const cd::Result r = cd::run(e.cloud ? std::shared_ptr<const ON_Geometry>(cloud(400)) : prepF.geometry, e.d, e.code, o);
        CHECK(r.ok);
        if (!r.ok) std::printf("    example %d: %s\n", k, r.error.c_str());
    }
    // the spikes: 80 quads become 320 triangles round 80 new points
    const cd::Result sp = cd::run(m, at::Domain::Face, ex[7].code, o);
    CHECK(sp.ok && ON_Mesh::Cast(sp.geometry.get())->FaceCount() == 320 && ON_Mesh::Cast(sp.geometry.get())->VertexCount() == 99 + 80);
}

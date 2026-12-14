// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 31B (docs/commands/ai_native_plan_check.md): MCP's check tool, its core (runChecks).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/Document.h"
#include "core/ModelCheck.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
ON_Brep box(double x, double y, double z, double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(x, y, z), P(x + sx, y, z), P(x + sx, y + sy, z), P(x, y + sy, z),
                       P(x, y, z + sz), P(x + sx, y, z + sz), P(x + sx, y + sy, z + sz), P(x, y + sy, z + sz)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return *b;
}
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
const dn::Info* result(const dn::Info& r, const std::string& check, size_t nth = 0)
{
    const dn::Info* list = r.get("results");
    if (!list) return nullptr;
    for (const auto& row : list->list)
        if (row.get("check") && row.get("check")->text == check && nth-- == 0) return &row;
    return nullptr;
}
double num(const dn::Info* row, const char* key) { return row && row->get(key) ? row->get(key)->number : std::nan(""); }
bool flag(const dn::Info* row, const char* key) { return row && row->get(key) && row->get(key)->flag; }
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
}  // namespace

// Row 5: two boxes 0.5 apart: the nearest distance 0.5, no interference; "leave 0.5" passes, "leave 1" does not.
TEST(model_check_clearance)
{
    dn::Document doc;
    const auto a = doc.add(box(0, 0, 0, 10, 10, 10));
    const auto b = doc.add(box(10.5, 0, 0, 10, 10, 10));
    dn::CheckRequest q;
    q.ids = {a};
    q.against = {b};
    q.checks = {"clearance"};
    q.clearance = 0.5;
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* c = result(r, "clearance");
    CHECK(c && c->get("state")->text == "clear");
    CHECK(near(num(c, "distance"), 0.5, 1e-6));
    CHECK(flag(c, "pass") && flag(&r, "pass"));
    CHECK(c && c->get("point_a") && near(c->get("point_a")->list[0].number, 10, 1e-6) && near(c->get("point_b")->list[0].number, 10.5, 1e-6));
    q.clearance = 1;
    const dn::Info r1 = dn::runChecks(doc, q);
    CHECK(!flag(&r1, "pass") && r1.get("failed")->list.size() == 1 && has(r1.get("failed")->list[0].text, "less than the 1 required"));

    // Through each other: intersect, with the overlap's volume (5 x 10 x 10).
    const auto d = doc.add(box(5, 0, 0, 10, 10, 10));
    dn::CheckRequest i;
    i.ids = {a, d};
    i.checks = {"clearance"};
    const dn::Info ri = dn::runChecks(doc, i);
    const dn::Info* ci = result(ri, "clearance");
    CHECK(ci && ci->get("state")->text == "intersect" && near(num(ci, "overlap_volume"), 500, 1e-3) && !flag(ci, "pass"));
    // One inside the other: intersect too (the inner one's volume).
    const auto inner = doc.add(box(2, 2, 2, 2, 2, 2));
    i.ids = {a, inner};
    const dn::Info rin = dn::runChecks(doc, i);
    CHECK(result(rin, "clearance") && result(rin, "clearance")->get("state")->text == "intersect" && near(num(result(rin, "clearance"), "overlap_volume"), 8, 1e-3));
    // Touching faces: touch, no interference; with a clearance asked, too close.
    const auto t = doc.add(box(0, 10, 0, 10, 10, 10));
    i.ids = {a, t};
    const dn::Info rt = dn::runChecks(doc, i);
    CHECK(result(rt, "clearance") && result(rt, "clearance")->get("state")->text == "touch" && flag(&rt, "pass"));
}

// Row 6: a cup with walls and a bottom 2 thick: the thinnest wall about 2, with where; a minimum of 2.5 fails.
TEST(model_check_wall)
{
    const ON_Brep outer = box(0, 0, 0, 20, 20, 20), hole = box(2, 2, 2, 16, 16, 30);
    const dn::BooleanResult cut = dn::booleanSolids(outer, hole, dn::BooleanOp::Difference, 0.001);
    CHECK(cut.error.empty() && cut.breps.size() == 1);
    if (cut.breps.empty()) return;
    dn::Document doc;
    const auto cup = doc.add(*cut.breps[0]);
    dn::CheckRequest q;
    q.ids = {cup};
    q.checks = {"wall"};
    q.minWall = 1.5;
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* w = result(r, "wall");
    std::printf("  wall: %s\n", w ? w->json().c_str() : "none");
    CHECK(w && near(num(w, "thinnest"), 2, 0.02) && flag(w, "pass"));
    CHECK(w && w->get("at") && w->get("accuracy") && num(w, "samples") > 100);
    q.minWall = 2.5;
    const dn::Info r2 = dn::runChecks(doc, q);
    CHECK(!flag(&r2, "pass") && has(r2.get("failed")->list[0].text, "thinner than the 2.5 required"));
    // Printable with walls of at least 1: yes.
    q.checks = {"printable"};
    q.minWall = 1;
    const dn::Info rp = dn::runChecks(doc, q);
    std::printf("  printable: %s\n", rp.json().c_str());
    CHECK(flag(&rp, "pass"));
}

// Row 7: an open polysurface (a box without its top) is not printable: not closed, with where its open edges are.
TEST(model_check_printable_open)
{
    ON_Brep b = box(0, 0, 0, 10, 10, 10);
    int top = -1;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_BoundingBox fb = b.m_F[f].BoundingBox();
        if (fb.m_min.z > 9.99) top = f;
    }
    CHECK(top >= 0);
    b.DeleteFace(b.m_F[top], true);
    b.Compact();
    dn::Document doc;
    const auto id = doc.add(b);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"printable"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* p = result(r, "printable");
    CHECK(p && !flag(p, "pass") && has(p->get("summary")->text, "not closed: 4 open edges"));
    // By id with no checks named: valid passes, closed and volume do not. (Batch 32A: checking the whole model, an
    // open polysurface is not judged closed or for a volume; it is listed in not_checked.)
    dn::CheckRequest byId;
    byId.ids = {id};
    const dn::Info ra = dn::runChecks(doc, byId);
    CHECK(flag(result(ra, "valid"), "pass") && !flag(result(ra, "closed"), "pass") && !flag(result(ra, "volume"), "pass"));
    CHECK(result(ra, "closed") && num(result(ra, "closed"), "open_edges") == 4);
    const dn::Info rw = dn::runChecks(doc, dn::CheckRequest{});
    CHECK(flag(&rw, "pass") && rw.get("not_checked") && rw.get("not_checked")->list.size() == 1);
}

// Dimension requirements: the same expect as a plan step; the numbers are get_object's.
TEST(model_check_expect)
{
    dn::Document doc;
    const auto a = doc.add(box(0, 0, 0, 40, 20, 6));
    dn::CheckRequest q;
    q.ids = {a};
    dn::Expect e;
    e.kind = "Brep";
    e.closed = true;
    e.size = ON_3dVector(40, 20, 6);
    e.volume = 4800;
    e.tol = 0.01;
    e.ignored = {"new"};
    q.expect = {e};
    q.checks = {"expect"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* x = result(r, "expect");
    CHECK(x && flag(x, "pass") && x->get("items")->list.size() == 4 && x->get("ignored"));
    dn::Expect wrong = e;
    wrong.size = ON_3dVector(40, 20, 8);
    wrong.volume = 6400;
    q.expect = {e, wrong};
    const dn::Info r2 = dn::runChecks(doc, q);
    CHECK(!flag(&r2, "pass") && flag(result(r2, "expect", 0), "pass") && !flag(result(r2, "expect", 1), "pass"));
    CHECK(has(r2.get("failed")->list[0].text, "size is [40,20,6], wanted [40,20,8]"));
    // An unknown check is refused with the list.
    q.checks = {"bogus"};
    CHECK(has(dn::runChecks(doc, q).get("error")->text, "No check 'bogus'"));
}

// Symmetry about a plane: a box is symmetric across x through its middle; with a bump on one side it is not.
TEST(model_check_symmetry)
{
    dn::Document doc;
    const auto a = doc.add(box(0, 0, 0, 20, 10, 10));
    dn::CheckRequest q;
    q.ids = {a};
    q.checks = {"symmetry"};
    q.symmetry = dn::SymmetryPlane{"x", {}, {}};
    const dn::Info r = dn::runChecks(doc, q);
    CHECK(flag(&r, "pass") && near(num(result(r, "symmetry"), "deviation"), 0, 1e-6));
    const ON_Brep body = box(0, 0, 0, 20, 10, 10), bump = box(14, 3, 10, 4, 4, 3);
    const dn::BooleanResult u = dn::booleanSolids(body, bump, dn::BooleanOp::Union, 0.001);
    CHECK(u.error.empty() && u.breps.size() == 1);
    if (u.breps.empty()) return;
    const auto b = doc.add(*u.breps[0]);
    q.ids = {b};
    q.symmetry = dn::SymmetryPlane{"", ON_3dPoint(10, 0, 0), ON_3dVector(1, 0, 0)};
    const dn::Info r2 = dn::runChecks(doc, q);
    const dn::Info* s = result(r2, "symmetry");
    std::printf("  symmetry: %s\n", s ? s->json().c_str() : "none");
    CHECK(s && !flag(s, "pass") && num(s, "deviation") > 1);
    // Across y it still is (the bump is in the middle in y).
    q.symmetry = dn::SymmetryPlane{"y", ON_3dPoint(10, 5, 0), {}};
    const dn::Info r3 = dn::runChecks(doc, q);
    CHECK(flag(&r3, "pass"));
}

// A mesh passing through itself: two triangles crossing; and none in a closed box mesh.
TEST(model_check_mesh_self_intersection)
{
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, 0)), m.m_V.Append(ON_3fPoint(10, 0, 0)), m.m_V.Append(ON_3fPoint(0, 10, 0));
    m.m_V.Append(ON_3fPoint(2, 2, -5)), m.m_V.Append(ON_3fPoint(2, 2, 5)), m.m_V.Append(ON_3fPoint(2, 8, 5));
    m.SetTriangle(m.m_F.Count(), 0, 1, 2);
    m.SetTriangle(m.m_F.Count(), 3, 4, 5);
    CHECK(dn::meshSelfIntersections(m, 0.001, 10).size() >= 1);
    ON_Mesh boxMesh;
    ON_3dPoint c[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    for (const auto& p : c) boxMesh.m_V.Append(ON_3fPoint(p));
    const int q[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& f : q) boxMesh.SetQuad(boxMesh.m_F.Count(), f[0], f[1], f[2], f[3]);
    CHECK(dn::meshSelfIntersections(boxMesh, 0.001, 10).empty());
    dn::Document doc;
    const auto id = doc.add(boxMesh);
    dn::CheckRequest pq;
    pq.ids = {id};
    pq.checks = {"printable"};
    const dn::Info r = dn::runChecks(doc, pq);
    std::printf("  mesh printable: %s\n", r.json().c_str());
    CHECK(flag(&r, "pass"));
}

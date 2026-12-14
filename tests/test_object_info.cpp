// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Object details for AI clients (batch 26 card A, docs/commands/mcp_knowledge.md, rows 1, 2, 5, 6): an object's box and
// size, get_object's details, and list_faces / list_edges by index with paging. The fillet rows (3, 4) need OCCT and
// are in tests/occt/test_occt_object_info.cpp.
#include <cmath>
#include <memory>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshReduce.h"
#include "core/ObjectInfo.h"
#include "core/RemoveFeature.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void line(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    const dn::Object& last() const { return doc.objects().back(); }
};

double num(const dn::Info* i) { return i && i->kind == dn::Info::Kind::Number ? i->number : NAN; }
bool flag(const dn::Info* i) { return i && i->kind == dn::Info::Kind::Bool && i->flag; }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool point(const dn::Info* i, double x, double y, double z, double tol = 1e-6)
{
    return i && i->list.size() == 3 && near(i->list[0].number, x, tol) && near(i->list[1].number, y, tol) && near(i->list[2].number, z, tol);
}

}  // namespace

TEST(object_info_numbers_and_json)
{
    CHECK(dn::sig6(62.83185307) == 62.8319);
    CHECK(dn::sig6(-1e-14) == 0);
    CHECK(dn::sig6(123456789.0) == 123457000.0);
    dn::Info m = dn::Info::mapOf();
    m.set("a", dn::Info::of(1));
    m.set("b", dn::Info::listOf({dn::Info::of(true), dn::Info::of("x\"y")}));
    m.set("a", dn::Info::of(2.5));
    CHECK(m.json() == "{\"a\":2.5,\"b\":[true,\"x\\\"y\"]}");
}

// Rows 1 and 2: Box 0,0,0 10,20,0 5: size 10 x 20 x 5; closed, valid, 6 faces, 12 edges, volume 1000.
TEST(object_info_box)
{
    Session s;
    s.line({"Box", "0,0,0", "10,20,0", "5"});
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    if (s.doc.objects().size() != 1) return;
    const dn::Info box = dn::boxInfo(dn::objectBox(s.doc, s.last()));
    CHECK(point(box.get("size"), 10, 20, 5));
    CHECK(point(box.get("min"), 0, 0, 0) && point(box.get("max"), 10, 20, 5));
    const dn::Info d = dn::objectDetails(s.doc, s.last());
    CHECK(flag(d.get("closed")) && flag(d.get("valid")));
    CHECK(num(d.get("faces")) == 6 && num(d.get("edges")) == 12 && num(d.get("open_edges")) == 0);
    CHECK(near(num(d.get("volume")), 1000, 1e-3));
    CHECK(near(num(d.get("area")), 2 * (200 + 50 + 100), 1e-3));
    CHECK(point(d.get("volume_centroid"), 5, 10, 2.5, 1e-4));
    CHECK(point(d.get("centre"), 5, 10, 2.5));

    // Its faces: six planes, each with four neighbours, none tangent; the point in each one's middle with its outward normal.
    const dn::Info f = dn::listFaces(s.doc, s.last());
    CHECK(num(f.get("faces_total")) == 6 && !f.get("next"));
    const dn::Info* rows = f.get("faces");
    CHECK(rows && rows->list.size() == 6);
    if (!rows) return;
    for (const dn::Info& r : rows->list) {
        CHECK(r.get("type")->text == "plane");
        CHECK(r.get("neighbours")->list.size() == 4 && r.get("tangent_neighbours")->list.empty());
        // The normal points away from the box's centre.
        const dn::Info* p = r.get("point");
        const dn::Info* n = r.get("normal");
        const double out = (p->list[0].number - 5) * n->list[0].number + (p->list[1].number - 10) * n->list[1].number +
                           (p->list[2].number - 2.5) * n->list[2].number;
        CHECK(out > 0);
        // The point is the face's middle: on the box's centre lines.
        const int axis = std::abs(n->list[0].number) > 0.5 ? 0 : std::abs(n->list[1].number) > 0.5 ? 1 : 2;
        const double mid[3] = {5, 10, 2.5};
        for (int k = 0; k < 3; ++k)
            if (k != axis) CHECK(near(p->list[size_t(k)].number, mid[k], 1.0));
        CHECK(r.get("fillet") && !r.get("fillet")->flag);  // batch 32B: always given (core/Features), a box has none
    }
    // Its edges: twelve lines, each between two faces, none tangent, none open; lengths 10, 20 or 5.
    const dn::Info e = dn::listEdges(s.doc, s.last());
    const dn::Info* er = e.get("edges");
    CHECK(er && er->list.size() == 12);
    if (!er) return;
    double total = 0;
    for (const dn::Info& r : er->list) {
        CHECK(r.get("type")->text == "line" && r.get("faces")->list.size() == 2);
        CHECK(!flag(r.get("tangent")) && !flag(r.get("open")));
        total += num(r.get("length"));
    }
    CHECK(near(total, 4 * (10 + 20 + 5), 1e-6));
    CHECK(f.get("note")->text.find("change after an edit") != std::string::npos && f.get("note")->text.find("last across edits") != std::string::npos);  // card 60A
}

// Row 5: Circle 0,0,0 10: closed, planar, length 62.8319, centre 0,0,0, radius 10.
TEST(object_info_circle)
{
    Session s;
    s.line({"Circle", "0,0,0", "10"});
    CHECK(s.doc.objects().size() == 1);
    if (s.doc.objects().size() != 1) return;
    const dn::Info d = dn::objectDetails(s.doc, s.last());
    CHECK(flag(d.get("closed")) && flag(d.get("planar")));
    CHECK(num(d.get("length")) == 62.8319);
    CHECK(d.get("shape") && d.get("shape")->text == "circle");
    CHECK(point(d.get("centre"), 0, 0, 0) && num(d.get("radius")) == 10);
    CHECK(point(d.get("box")->get("size"), 20, 20, 0));
    // Not a polysurface: no faces to list.
    const dn::Info f = dn::listFaces(s.doc, s.last());
    CHECK(f.get("error") && f.get("error")->text.find("polysurfaces only") != std::string::npos);
}

// A line and a mesh, briefly.
TEST(object_info_line_and_mesh)
{
    Session s;
    s.line({"Line", "0,0,0", "3,4,0"});
    CHECK(s.doc.objects().size() == 1);
    if (s.doc.objects().empty()) return;
    dn::Info d = dn::objectDetails(s.doc, s.last());
    CHECK(d.get("shape")->text == "line" && num(d.get("length")) == 5 && !flag(d.get("closed")));
    CHECK(point(d.get("end"), 3, 4, 0) && num(d.get("degree")) == 1);
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, 0));
    m.m_V.Append(ON_3fPoint(1, 0, 0));
    m.m_V.Append(ON_3fPoint(0, 1, 0));
    m.SetTriangle(0, 0, 1, 2);
    m.m_F.SetCount(1);
    const dn::ObjectId id = s.doc.add(m);
    d = dn::objectDetails(s.doc, *s.doc.find(id));
    CHECK(num(d.get("vertices")) == 3 && num(d.get("faces")) == 1 && !flag(d.get("closed")) && near(num(d.get("area")), 0.5));
}

// Row 6: a polysurface of 2000 faces (a 50 x 40 mesh turned into one): 500 rows and "next", and 2000 rows in all.
TEST(object_info_paging)
{
    ON_Mesh m;
    const int nx = 50, ny = 40;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m.m_V.Append(ON_3fPoint(float(i), float(j), float(0.01 * i * j)));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            ON_MeshFace& f = m.m_F.AppendNew();
            f.vi[0] = a, f.vi[1] = a + 1, f.vi[2] = a + nx + 2, f.vi[3] = a + nx + 1;
        }
    std::unique_ptr<ON_Brep> b = dn::meshToNurb(m);
    CHECK(b && b->m_F.Count() == 2000);
    if (!b) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*b);
    std::set<int> seen;
    int from = 0, calls = 0;
    for (;;) {
        const dn::Info f = dn::listFaces(doc, *doc.find(id), from);
        ++calls;
        const dn::Info* rows = f.get("faces");
        if (!rows) break;
        if (calls == 1) CHECK(rows->list.size() == 500 && num(f.get("next")) == 500);
        for (const dn::Info& r : rows->list) seen.insert(int(num(r.get("index"))));
        if (!f.get("next")) break;
        from = int(num(f.get("next")));
        if (calls > 10) break;
    }
    CHECK(calls == 4 && seen.size() == 2000 && *seen.begin() == 0 && *seen.rbegin() == 1999);
    // Edges page the same way; an inside edge joins two faces, an outside one is open.
    const dn::Info e = dn::listEdges(doc, *doc.find(id), 0, 10000);
    CHECK(e.get("edges")->list.size() == 500 && e.get("next"));
    const dn::Info d = dn::objectDetails(doc, *doc.find(id));
    CHECK(num(d.get("faces")) == 2000 && num(d.get("open_edges")) == 2 * (nx + ny) && !flag(d.get("closed")));
}

TEST(not_selectable_while_revealed)
{
    // Card 39M2c: while ShowSelected (UnlockSelected) waits, the hidden (locked) objects are the ones MCP's select takes.
    dn::Document doc;
    const auto shown = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    const auto hidden = doc.add(ON_LineCurve(ON_3dPoint(0, 1, 0), ON_3dPoint(1, 1, 0)));
    doc.setState(hidden, true, false);
    CHECK(!dn::notSelectableWhy(doc, *doc.find(hidden)).empty() && dn::notSelectableWhy(doc, *doc.find(shown)).empty());
    dn::CommandRunner run{doc};
    run.typed("ShowSelected");
    CHECK(run.active());
    CHECK(dn::notSelectableWhy(doc, *doc.find(hidden)).empty() && !dn::notSelectableWhy(doc, *doc.find(shown)).empty());
    doc.setSelection({hidden});
    run.typed("");
    CHECK(!run.active() && !doc.find(hidden)->hidden);
    CHECK(dn::notSelectableWhy(doc, *doc.find(hidden)).empty());
}

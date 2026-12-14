// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// list_faces / list_edges on filleted solids (batch 26 card A, docs/commands/mcp_knowledge.md, rows 3 and 4). Built only
// with OCCT (dnurbs_occt_tests): the rounding and the tangent fillet chain finder installed as the app does.
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/RemoveFeature.h"
#include "occt/OcctFillet.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

void install()
{
    dn::occt::installEdgeRounding();
    dn::occt::installFeatureRemoval();
}

bool flag(const dn::Info* i) { return i && i->kind == dn::Info::Kind::Bool && i->flag; }

// The edge of `b` from a to b (either way), or -1.
int edgeBetween(const ON_Brep& b, const ON_3dPoint& p, const ON_3dPoint& q)
{
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_3dPoint s = b.m_E[i].PointAtStart(), e = b.m_E[i].PointAtEnd();
        if ((s.DistanceTo(p) < 1e-6 && e.DistanceTo(q) < 1e-6) || (s.DistanceTo(q) < 1e-6 && e.DistanceTo(p) < 1e-6)) return i;
    }
    return -1;
}

}  // namespace

// Rows 3 and 4: the 10 x 20 x 5 box, its top front edge rounded 2: 7 faces, 6 planes and a cylinder; the cylinder
// looks like a fillet and meets two planes tangent; the two edges along its sides are tangent, no other.
TEST(object_info_filleted_box)
{
    install();
    CHECK(dn::featureRemovalAvailable());
    auto b = box(0, 0, 0, 10, 20, 5);
    const int edge = b ? edgeBetween(*b, P(0, 0, 5), P(10, 0, 5)) : -1;
    CHECK(edge >= 0);
    if (edge < 0) return;
    dn::OcctEdgeResult r = dn::occt::roundEdges(*b, {edge}, 2, false, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*r.brep);
    const dn::Object& o = *doc.find(id);

    const dn::Info f = dn::listFaces(doc, o);
    const dn::Info* rows = f.get("faces");
    CHECK(rows && rows->list.size() == 7);
    if (!rows) return;
    int planes = 0, cylinders = 0, fillets = 0;
    std::set<int> planeIdx;
    for (const dn::Info& row : rows->list) {
        const std::string type = row.get("type")->text;
        if (type == "plane") ++planes, planeIdx.insert(int(row.get("index")->number));
        CHECK(row.get("fillet") != nullptr);  // OCCT installed: the flag is there
        if (flag(row.get("fillet"))) ++fillets;
    }
    for (const dn::Info& row : rows->list) {
        if (row.get("type")->text != "cylinder") continue;
        ++cylinders;
        CHECK(flag(row.get("fillet")));
        CHECK(std::abs(row.get("radius")->number - 2) < 1e-3);
        const dn::Info* tn = row.get("tangent_neighbours");
        CHECK(tn && tn->list.size() == 2);
        if (tn)
            for (const dn::Info& k : tn->list) CHECK(planeIdx.count(int(k.number)) == 1);
        // Its middle point is on the round, its normal pointing out (forward and up, away from the box).
        const dn::Info* n = row.get("normal");
        CHECK(n && n->list[1].number < -0.5 && n->list[2].number > 0.5);
        const dn::Info* p = row.get("point");
        CHECK(p && std::abs(p->list[0].number - 5) < 1.0);
    }
    CHECK(planes == 6 && cylinders == 1 && fillets == 1);

    const dn::Info e = dn::listEdges(doc, o);
    const dn::Info* er = e.get("edges");
    CHECK(er != nullptr);
    if (!er) return;
    int tangent = 0, arcs = 0;
    for (const dn::Info& row : er->list) {
        if (flag(row.get("tangent"))) {
            ++tangent;
            CHECK(row.get("type")->text == "line" && std::abs(row.get("length")->number - 10) < 1e-6);
        }
        if (row.get("type")->text == "arc") {
            ++arcs;
            CHECK(std::abs(row.get("radius")->number - 2) < 1e-3);
        }
        CHECK(!flag(row.get("open")));
    }
    CHECK(tangent == 2 && arcs == 2);
    const dn::Info d = dn::objectDetails(doc, o);
    CHECK(flag(d.get("closed")) && d.get("faces")->number == 7 && d.get("edges")->number == 15);
    // Its size is still 10 x 20 x 5: OCCT's faces lie on larger surfaces, trimmed by inside iso lines; only the trimmed
    // faces count (SplitIso's insideTrims took such a face as untrimmed before batch 26A).
    const dn::Info* size = d.get("box") ? d.get("box")->get("size") : nullptr;
    CHECK(size && std::abs(size->list[0].number - 10) < 1e-6 && std::abs(size->list[1].number - 20) < 1e-6 &&
          std::abs(size->list[2].number - 5) < 1e-6);
    for (const dn::Info& row : rows->list) {
        // Each face's point is in its middle: halfway along x (every face here but the two ends spans x 0 to 10).
        const dn::Info* p = row.get("point");
        const dn::Info* n = row.get("normal");
        if (p && n && std::abs(n->list[0].number) < 0.5) CHECK(std::abs(p->list[0].number - 5) < 0.5);
        const dn::Info* fb = row.get("box");
        CHECK(fb && fb->get("min")->list[0].number > -1e-6 && fb->get("max")->list[0].number < 10 + 1e-6);
    }
}

// A box with all twelve edges rounded: every round face looks like a fillet and names its chain; no flat face does.
TEST(object_info_rounded_box_chain)
{
    install();
    auto b = box(0, 0, 0, 10, 10, 10);
    std::vector<int> all;
    for (int i = 0; b && i < b->m_E.Count(); ++i) all.push_back(i);
    dn::OcctEdgeResult r = dn::occt::roundEdges(*b, all, 1, false, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*r.brep);
    const dn::Info f = dn::listFaces(doc, *doc.find(id));
    int fillets = 0, flat = 0;
    for (const dn::Info& row : f.get("faces")->list) {
        if (row.get("type")->text == "plane") {
            ++flat;
            CHECK(!flag(row.get("fillet")));
        } else {
            fillets += flag(row.get("fillet")) ? 1 : 0;
            CHECK(row.get("fillet_chain") && row.get("fillet_chain")->list.size() == 20);
        }
    }
    CHECK(flat == 6 && fillets == 20);
}

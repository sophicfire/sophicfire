// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// list_features on parts filleted and chamfered with OCCT (batch 32B, docs/commands/ai_native_features.md, row 6): a
// plate with two through holes, a counterbored hole and four rounded corners lists the three holes and the four
// rounds (R3); a box with every edge rounded is one fillet (cylinders and sphere corners); chamfered edges give their
// distance.
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/Document.h"
#include "core/Features.h"
#include "core/ObjectInfo.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

int edgeBetween(const ON_Brep& b, const ON_3dPoint& p, const ON_3dPoint& q)
{
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_3dPoint s = b.m_E[i].PointAtStart(), e = b.m_E[i].PointAtEnd();
        if ((s.DistanceTo(p) < 1e-6 && e.DistanceTo(q) < 1e-6) || (s.DistanceTo(q) < 1e-6 && e.DistanceTo(p) < 1e-6)) return i;
    }
    return -1;
}

std::unique_ptr<ON_Brep> cut(const ON_Brep& a, const ON_Brep& b)
{
    dn::BooleanResult r = dn::booleanSolids(a, b, dn::BooleanOp::Difference, kTol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}

std::vector<const dn::Info*> ofType(const dn::Info& list, const std::string& type)
{
    std::vector<const dn::Info*> out;
    for (const dn::Info& r : list.get("features")->list)
        if (r.get("type") && r.get("type")->text == type) out.push_back(&r);
    return out;
}
double val(const dn::Info& r, const char* k) { return r.get(k) ? r.get(k)->number : -1e9; }
bool near(double a, double b, double t = 1e-3) { return std::abs(a - b) <= t; }

}  // namespace

TEST(occt_features_6_plate_holes_and_rounds)
{
    auto plate = box(0, 0, 0, 60, 40, 8);
    for (const ON_3dPoint& c : {P(10, 10, -1), P(50, 10, -1), P(30, 28, -1)}) {
        auto hole = cylinder(ON_Plane(c, ON_3dVector::ZAxis), 3, 10);
        plate = plate && hole ? cut(*plate, *hole) : nullptr;
    }
    auto cb = cylinder(ON_Plane(P(30, 28, 4), ON_3dVector::ZAxis), 5.5, 5);
    plate = plate && cb ? cut(*plate, *cb) : nullptr;
    CHECK(plate != nullptr);
    if (!plate) return;
    std::vector<int> corners;
    for (const ON_3dPoint& c : {P(0, 0), P(60, 0), P(60, 40), P(0, 40)}) corners.push_back(edgeBetween(*plate, c, c + ON_3dVector(0, 0, 8)));
    for (int e : corners) CHECK(e >= 0);
    dn::OcctEdgeResult r = dn::occt::roundEdges(*plate, corners, 3, false, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    dn::Document doc;
    const dn::ObjectId id = doc.add(*r.brep);
    const dn::Info list = dn::listFeatures(doc, *doc.find(id));
    const auto holes = ofType(list, "hole");
    CHECK(holes.size() == 3);
    int cbs = 0;
    for (const dn::Info* h : holes) {
        CHECK(near(val(*h, "diameter"), 6) && near(val(*h, "depth"), 8));
        if (const dn::Info* c = h->get("counterbore")) {
            ++cbs;
            CHECK(near(val(*c, "diameter"), 11) && near(val(*c, "depth"), 4));
        }
    }
    CHECK(cbs == 1);
    const auto fillets = ofType(list, "fillet");
    CHECK(fillets.size() == 4);
    for (const dn::Info* f : fillets) {
        CHECK(near(val(*f, "radius"), 3) && f->get("convex") && f->get("convex")->flag);
        CHECK(f->get("faces")->list.size() == 1 && f->get("edges")->list.size() == 2 && f->get("between")->list.size() == 2);
    }
    // list_faces flags exactly those four faces.
    int flagged = 0;
    const dn::Info faces = dn::listFaces(doc, *doc.find(id));
    for (const dn::Info& row : faces.get("faces")->list)
        if (row.get("fillet") && row.get("fillet")->flag) ++flagged;
    CHECK(flagged == 4);
}

TEST(occt_features_all_edges_rounded_and_chamfered)
{
    auto b = box(0, 0, 0, 20, 10, 6);
    std::vector<int> all;
    for (int i = 0; i < b->m_E.Count(); ++i) all.push_back(i);
    dn::OcctEdgeResult r = dn::occt::roundEdges(*b, all, 1, false, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        dn::Document doc;
        const dn::ObjectId id = doc.add(*r.brep);
        const dn::Info list = dn::listFeatures(doc, *doc.find(id));
        const auto fillets = ofType(list, "fillet");
        CHECK(fillets.size() == 1);
        if (fillets.size() == 1) CHECK(fillets[0]->get("faces")->list.size() == 20 && near(val(*fillets[0], "radius"), 1));
    }
    const int top = edgeBetween(*b, P(0, 0, 6), P(20, 0, 6));
    dn::OcctEdgeResult c = dn::occt::roundEdges(*b, {top}, 1.5, true, kTol);
    CHECK(c.brep != nullptr);
    if (c.brep) {
        dn::Document doc;
        const dn::ObjectId id = doc.add(*c.brep);
        const dn::Info list = dn::listFeatures(doc, *doc.find(id));
        const auto chamfers = ofType(list, "chamfer");
        CHECK(chamfers.size() == 1 && ofType(list, "fillet").empty());
        if (chamfers.size() == 1) CHECK(near(val(*chamfers[0], "distance"), 1.5));
    }
}

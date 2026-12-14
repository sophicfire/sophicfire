// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39C1 (docs/commands/batch39_plan.md, 39C item 4): FilletEdge, edit keeps a variable fillet variable (it used to come
// back with one radius). Built only with OCCT (dnurbs_occt_tests): OCCT's rounding and RemoveFeature installed.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Features.h"
#include "core/Measure.h"
#include "occt/OcctFillet.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::occt::installEdgeRounding();
        dn::occt::installFeatureRemoval();
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    void face(dn::ObjectId id, int f) { run.input(dn::Input::pickedFace(id, f, ON_3dPoint::UnsetPoint)); }
};

// The fillet feature's radii (start, end; both 0 when it is not variable) and its constant radius.
struct Radii {
    double a = 0, b = 0, r = 0;
    int face = -1;
};
Radii radii(const ON_Brep& b)
{
    Radii out;
    for (const dn::Feature& f : dn::recognizeFeatures(b, kTol).features) {
        if (f.type != "fillet" || f.faces.empty()) continue;
        out.face = f.faces[0];
        if (const dn::Info* s = f.info.get("radius_start")) out.a = s->number;
        if (const dn::Info* e = f.info.get("radius_end")) out.b = e->number;
        if (const dn::Info* r = f.info.get("radius")) out.r = r->number;
    }
    return out;
}

}  // namespace

TEST(batch39c1_variable_fillet_edit_stays_variable)
{
    Session s;
    auto b = box(0, 0, 0, 10, 10, 10);
    const auto front = edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.y) < 1e-6 && std::abs(p.z - 10) < 1e-6; });
    CHECK(front.size() == 1);
    if (front.size() != 1) return;
    // R 1 at x 0, R 2 at x 10.
    dn::EdgeShape sh;
    sh.edge = front[0];
    sh.radii = {{ON_3dPoint(0, 0, 10), 1.0}, {ON_3dPoint(10, 0, 10), 2.0}};
    auto made = dn::occt::shapeEdges(*b, {sh}, false, kTol);
    CHECK(made.brep && made.brep->IsSolid());
    if (!made.brep) return;
    const Radii before = radii(*made.brep);
    std::printf("  39C1 variable fillet: R %.4g to %.4g (constant %.4g)\n", before.a, before.b, before.r);
    CHECK(before.face >= 0 && std::abs(std::min(before.a, before.b) - 1) < 0.1 && std::abs(std::max(before.a, before.b) - 2) < 0.1);
    const dn::ObjectId id = s.doc.add(*made.brep);
    CHECK(s.run.start("FilletEdge", "edit"));
    s.face(id, before.face);
    s.run.input(dn::Input::typed("4"));  // the largest radius 2 -> 4: the whole fillet twice as large
    CHECK(!s.run.active());
    const Radii after = radii(*s.brep(id));
    std::printf("  39C1 after the edit to 4: R %.4g to %.4g (constant %.4g); said: %s", after.a, after.b, after.r, s.said.c_str());
    CHECK(s.brep(id)->IsSolid());
    CHECK(after.r == 0 && std::abs(std::min(after.a, after.b) - 2) < 0.2 && std::abs(std::max(after.a, after.b) - 4) < 0.2);
    CHECK(has(s.said, "Fillet changed from R ") && has(s.said, "(variable, the largest end 4)"));
}

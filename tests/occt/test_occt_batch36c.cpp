// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 36C (docs/commands/batch36_gaps.md): FilletEdge, edit changes several tangent chains in one edit. Built only with
// OCCT (dnurbs_occt_tests): RemoveFeature's defeaturing and OCCT's rounding installed as the app does.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "occt/OcctFillet.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A fillet of radius r along a straight edge of length L takes away (r^2 - pi r^2 / 4) L.
double cut(double r, double length) { return (r * r - ON_PI * r * r / 4) * length; }

// A 10 box at x0 with its top front edge (y 0, z 10) and its bottom back edge (y 10, z 0) rounded r: two chains that
// do not touch.
std::unique_ptr<ON_Brep> twoFillets(double x0, double r)
{
    auto b = box(x0, 0, 0, x0 + 10, 10, 10);
    std::vector<int> two;
    for (int e : edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.y) < 1e-6 && std::abs(p.z - 10) < 1e-6; })) two.push_back(e);
    for (int e : edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.y - 10) < 1e-6 && std::abs(p.z) < 1e-6; })) two.push_back(e);
    if (two.size() != 2) return nullptr;
    return std::move(dn::occt::roundEdges(*b, two, r, false, kTol).brep);
}

// The curved face lying near y (the front fillet near 0, the back one near 10).
int filletFaceNear(const ON_Brep& b, double y)
{
    for (int i = 0; i < b.m_F.Count(); ++i) {
        if (b.m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-7)) continue;
        const ON_BoundingBox bb = b.m_F[i].BoundingBox();
        if (std::abs(bb.Center().y - y) < 3) return i;
    }
    return -1;
}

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

}  // namespace

// Two chains on one solid, both changed from R 1 to R 2 in one edit (one undo step); then both taken off with 0.
TEST(batch36c_fillet_edit_two_chains)
{
    Session s;
    auto b = twoFillets(0, 1);
    CHECK(b && b->IsSolid());
    if (!b) return;
    const dn::ObjectId id = s.doc.add(*b);
    CHECK(near(vol(*s.brep(id)), 1000 - 2 * cut(1, 10), 1e-6));
    CHECK(s.run.start("FilletEdge", "edit"));
    s.face(id, filletFaceNear(*s.brep(id), 0.5));
    CHECK(s.run.active());
    s.face(id, filletFaceNear(*s.brep(id), 9.5));
    CHECK(s.run.active() && has(s.said, "2 fillets chosen."));
    CHECK(!s.run.preview(ON_3dPoint::UnsetPoint).shapes.empty());
    s.run.typed("2");
    CHECK(!s.run.active());
    CHECK(has(s.said, "2 fillets changed from R 1 to R 2."));
    const ON_Brep* now = s.brep(id);
    CHECK(now->IsSolid());
    std::printf("  two chains R 1 -> R 2: volume %.4f (want %.4f)\n", vol(*now), 1000 - 2 * cut(2, 10));
    CHECK(near(vol(*now), 1000 - 2 * cut(2, 10), 1e-5));
    // One undo step for both.
    s.run.typed("Undo");
    CHECK(near(vol(*s.brep(id)), 1000 - 2 * cut(1, 10), 1e-6));
    // Enter after the picks asks for the radius; 0 takes both off.
    CHECK(s.run.start("FilletEdge", "edit"));
    s.face(id, filletFaceNear(*s.brep(id), 0.5));
    s.face(id, filletFaceNear(*s.brep(id), 9.5));
    s.run.typed("");
    CHECK(s.run.active() && has(s.run.prompt().text, "New radius <1>"));
    s.run.typed("0");
    CHECK(!s.run.active());
    CHECK(has(s.said, "2 fillets taken off"));
    CHECK(s.brep(id)->m_F.Count() == 6 && near(vol(*s.brep(id)), 1000, 1e-6));
}

// A chain clicked again is taken out: only the other one changes. One chain alone still reads as before.
TEST(batch36c_fillet_edit_chain_taken_out)
{
    Session s;
    auto b = twoFillets(0, 1);
    if (!b) return;
    const dn::ObjectId id = s.doc.add(*b);
    const int front = filletFaceNear(*s.brep(id), 0.5), back = filletFaceNear(*s.brep(id), 9.5);
    CHECK(s.run.start("FilletEdge", "edit"));
    s.face(id, front);
    s.face(id, back);
    s.face(id, back);
    CHECK(has(s.said, "That fillet is taken out of the edit (1 fillet chosen)."));
    s.run.typed("3");
    CHECK(!s.run.active() && has(s.said, "Fillet changed from R 1 to R 3."));
    CHECK(near(vol(*s.brep(id)), 1000 - cut(1, 10) - cut(3, 10), 1e-5));
    // A flat face is refused and the command goes on.
    CHECK(s.run.start("FilletEdge", "edit"));
    int flat = -1;
    for (int i = 0; i < s.brep(id)->m_F.Count() && flat < 0; ++i)
        if (s.brep(id)->m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-7)) flat = i;
    s.face(id, flat);
    CHECK(s.run.active() && has(s.said, "That face is not a fillet"));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
}

// Chains on two solids, in one edit: both solids changed, one undo step.
TEST(batch36c_fillet_edit_two_solids)
{
    Session s;
    auto a = twoFillets(0, 1), b = twoFillets(20, 1.5);
    if (!a || !b) return;
    const dn::ObjectId ia = s.doc.add(*a), ib = s.doc.add(*b);
    CHECK(s.run.start("FilletEdge", "edit"));
    s.face(ia, filletFaceNear(*s.brep(ia), 0.5));
    s.face(ib, filletFaceNear(*s.brep(ib), 9.5));
    s.run.typed("2");
    CHECK(!s.run.active());
    CHECK(has(s.said, "2 fillets changed from R 1, R 1.5 to R 2 (on 2 solids)."));
    CHECK(near(vol(*s.brep(ia)), 1000 - cut(1, 10) - cut(2, 10), 1e-5));
    CHECK(near(vol(*s.brep(ib)), 1000 - cut(1.5, 10) - cut(2, 10), 1e-5));
    s.run.typed("Undo");
    CHECK(near(vol(*s.brep(ia)), 1000 - 2 * cut(1, 10), 1e-6));
    CHECK(near(vol(*s.brep(ib)), 1000 - 2 * cut(1.5, 10), 1e-6));
}

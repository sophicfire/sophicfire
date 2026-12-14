// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cap (docs/commands/cap.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveTools.h"
#include "core/File3dm.h"
#include "core/Loft.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
ON_ArcCurve circleAt(double z, double r) { return ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, z), ON_3dVector(0, 0, 1)), r)); }
std::unique_ptr<ON_Brep> tube(double r, double h)
{
    std::string why;
    return dn::extrudeCurve(circleAt(0, r), ON_3dVector(0, 0, h), false, 0.001, why);
}
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
};
}  // namespace

TEST(cap_1_tube)
{
    auto t = tube(5, 10);
    CHECK(t && !t->IsSolid());
    const auto r = dn::capPlanarHoles(*t, 0.001);
    CHECK(r.brep && r.capped == 2 && r.openings == 2 && r.brep->IsValid() && r.brep->IsSolid());
    CHECK(r.brep && r.brep->m_F.Count() == 3 && near(dn::meshVolume(*r.brep), ON_PI * 25 * 10, 0.005));
}

TEST(cap_2_box)
{
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(8, 0), P(8, 5), P(0, 5), P(0, 0)}) pl.Append(p);
    std::string why;
    auto open = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 3), false, 0.001, why);
    const auto r = dn::capPlanarHoles(*open, 0.001);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 6 && std::abs(dn::meshVolume(*r.brep) - 120) < 1e-6);
}

TEST(cap_3_lofted_vase_shares_edges)
{
    const auto a = circleAt(0, 4), b = circleAt(8, 7), c = circleAt(16, 5);
    auto vase = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Normal, false, 0.001);
    const auto r = dn::capPlanarHoles(*vase.brep, 0.001);
    CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid() && dn::meshVolume(*r.brep) > 0);
    // Closed: every edge is shared by two faces.
    bool shared = r.brep != nullptr;
    if (r.brep)
        for (int i = 0; i < r.brep->m_E.Count(); ++i) shared = shared && r.brep->m_E[i].TrimCount() == 2;
    CHECK(shared);
}

TEST(cap_4_pipe_ends_are_rings)
{
    // Outer and inner walls in one object (r 5 and 3, height 10): each end becomes one ring face.
    auto outer = tube(5, 10), inner = tube(3, 10);
    ON_Brep pipe(*outer);
    pipe.Append(*inner);
    const auto r = dn::capPlanarHoles(pipe, 0.001);
    CHECK(r.brep && r.capped == 4 && r.brep->IsSolid());
    CHECK(r.brep && r.brep->m_F.Count() == 4);  // two walls, two rings
    CHECK(r.brep && near(dn::meshVolume(*r.brep), ON_PI * (25 - 9) * 10, 0.005));
}

TEST(cap_5_one_end_not_flat)
{
    const auto a = circleAt(0, 5);
    std::vector<ON_3dPoint> wavy;
    for (int k = 0; k < 8; ++k) {
        const double t = k * ON_PI / 4;
        wavy.push_back(P(5 * std::cos(t), 5 * std::sin(t), 10 + (k % 2 ? 2 : -2)));
    }
    auto top = dn::curveFromControlPoints(wavy, 3, true);
    auto srf = dn::loftCurves({&a, top.get()}, dn::LoftStyle::Normal, false, 0.001);
    CHECK(srf.brep != nullptr);
    if (!srf.brep) return;
    const auto r = dn::capPlanarHoles(*srf.brep, 0.001);
    CHECK(r.brep && r.capped == 1 && r.nonPlanar == 1 && !r.brep->IsSolid());
}

TEST(cap_6_7_8_command)
{
    Session s;
    auto t = tube(5, 10);
    const auto id = s.doc.add(*t);
    const auto crv = s.doc.add(circleAt(0, 2));
    s.doc.setSelection({id});
    s.run.typed("Cap");
    CHECK(!s.run.active() && s.brep(id)->IsSolid() && s.said.find("2 openings capped") != std::string::npos);
    CHECK(s.doc.isSelected(id) && s.doc.objects().size() == 2);  // the same object, still selected
    // Again: nothing to do.
    s.run.typed("Cap");
    CHECK(s.said == "No openings to cap.");
    // One undo goes back to the open tube.
    s.run.typed("Undo");  // undoes the first Cap (the second changed nothing)
    CHECK(!s.brep(id)->IsSolid() && s.doc.isSelected(id));
    // Curves only.
    s.doc.setSelection({crv});
    s.run.typed("Cap");
    CHECK(s.said.find("not curves") != std::string::npos);
}

TEST(cap_10_saved_and_reopened)
{
    Session s;
    auto outer = tube(5, 10), inner = tube(3, 10);
    ON_Brep pipe(*outer);
    pipe.Append(*inner);
    const auto id = s.doc.add(pipe);
    s.doc.setSelection({id});
    s.run.typed("Cap");
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_cap.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* b = ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(b && b->IsValid() && b->IsSolid() && near(dn::meshVolume(*b), ON_PI * 16 * 10, 0.005));
    std::filesystem::remove(path);
}

TEST(cap_nested_openings_across_objects)
{
    // An open box (20 x 20 x 10) with a tube (r 4) standing inside it, as two objects (user report): the
    // box's top and bottom become faces with a round hole; one solid with a hole through it.
    Session s;
    ON_Polyline pl;
    for (const auto& p : {P(-10, -10), P(10, -10), P(10, 10), P(-10, 10), P(-10, -10)}) pl.Append(p);
    std::string why;
    auto box = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 10), false, 0.001, why);
    auto hole = tube(4, 10);
    const auto b = s.doc.add(*box), h = s.doc.add(*hole);
    // A tube elsewhere is capped on its own.
    auto other = dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(P(40, 0, 0), ON_3dVector(0, 0, 1)), 3)), ON_3dVector(0, 0, 5),
                                  false, 0.001, why);
    const auto o = s.doc.add(*other);
    s.doc.setSelection({b, h, o});
    s.run.typed("Cap");
    CHECK(s.doc.objects().size() == 2 && s.doc.find(b) && !s.doc.find(h) && s.doc.find(o));
    const ON_Brep* r = s.brep(b);
    CHECK(r && r->IsValid() && r->IsSolid() && near(dn::meshVolume(*r), 4000 - ON_PI * 16 * 10, 0.005));
    CHECK(s.brep(o)->IsSolid() && near(dn::meshVolume(*s.brep(o)), ON_PI * 9 * 5, 0.005));
    CHECK(s.said.find("joined") != std::string::npos);
    // One undo brings both objects back, open.
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 3 && !s.brep(b)->IsSolid() && s.doc.find(h));
}

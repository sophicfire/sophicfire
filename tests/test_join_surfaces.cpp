// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Join, JoinCopy and Explode on surfaces (docs/commands/join_explode_surfaces.md, section 6).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
ON_PolylineCurve rect(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z), P(x0, y0, z)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
std::unique_ptr<ON_Brep> flat(const ON_Curve& c)
{
    auto r = dn::planarSurfaces({&c}, ON_3dVector::ZAxis, 0.001);
    return std::move(r.breps[0]);
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    std::vector<const ON_Brep*> breps() const
    {
        std::vector<const ON_Brep*> out;
        for (const auto& o : doc.objects())
            if (const auto* b = ON_Brep::Cast(o.geometry.get())) out.push_back(b);
        return out;
    }
    // The four sides of a 8 x 5 x 3 box, as separate surfaces.
    std::vector<dn::ObjectId> sides()
    {
        std::string why;
        auto open = dn::extrudeCurve(rect(0, 0, 8, 5), ON_3dVector(0, 0, 3), false, 0.001, why);
        std::vector<dn::ObjectId> ids;
        for (auto& f : dn::explodeBrep(*open)) ids.push_back(doc.add(*f));
        return ids;
    }
};
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
}  // namespace

TEST(join_srf_1_sides_back_together)
{
    Session s;
    auto ids = s.sides();
    CHECK(ids.size() == 4);
    s.doc.setSelection(ids);
    s.run.typed("Join");
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid() && b[0]->m_F.Count() == 4 && !b[0]->IsSolid());
    int shared = 0;
    for (int i = 0; b.size() == 1 && i < b[0]->m_E.Count(); ++i) shared += b[0]->m_E[i].TrimCount() == 2;
    CHECK(shared == 4);  // the four upright edges
    CHECK(s.said.find("4 surfaces joined into 1 polysurface") != std::string::npos);
}

TEST(join_srf_2_3_box_from_sides_bottom_top)
{
    for (bool flipOne : {false, true}) {
        Session s;
        auto ids = s.sides();
        auto bottom = flat(rect(0, 0, 8, 5, 0)), top = flat(rect(0, 0, 8, 5, 3));
        if (flipOne) top->Flip();  // its normal the wrong way: turned to agree
        ids.push_back(s.doc.add(*bottom));
        ids.push_back(s.doc.add(*top));
        s.doc.setSelection(ids);
        s.run.typed("Join");
        const auto b = s.breps();
        CHECK(b.size() == 1 && b[0]->IsValid() && b[0]->IsSolid() && b[0]->m_F.Count() == 6);
        CHECK(b.size() == 1 && std::abs(dn::meshVolume(*b[0]) - 120) < 1e-6);  // outward normals: positive
        CHECK(s.said.find("(1 closed)") != std::string::npos);
    }
}

TEST(join_srf_4_5_apart_and_partial)
{
    // Apart: nothing joined.
    Session s;
    const auto a = s.doc.add(*flat(rect(0, 0, 4, 4))), b = s.doc.add(*flat(rect(10, 0, 14, 4)));
    s.doc.setSelection({a, b});
    s.run.typed("Join");
    CHECK(s.breps().size() == 2 && s.said.find("No surfaces could be joined") != std::string::npos);
    // A long edge against a short one, touching along part of it (user report): the long edge is split
    // where the short one ends, and they join along the shared part (the rest stays open).
    Session t;
    const auto c = t.doc.add(*flat(rect(0, 0, 10, 4))), d = t.doc.add(*flat(rect(0, 4, 5, 8)));
    t.doc.setSelection({c, d});
    t.run.typed("Join");
    CHECK(t.breps().size() == 1 && t.said.find("2 surfaces joined into 1 polysurface") != std::string::npos);
    const ON_Brep* j = t.breps().empty() ? nullptr : t.breps()[0];
    int shared = 0;
    for (int i = 0; j && i < j->m_E.Count(); ++i) shared += j->m_E[i].TrimCount() == 2;
    CHECK(j && j->IsValid() && j->m_F.Count() == 2 && shared == 1);
}

TEST(join_srf_partial_then_merge)
{
    // The user's file: a square and a rectangle side by side, the rectangle's edge half as long. Joined,
    // then MergeAllCoplanarFaces makes one L-shaped face.
    Session s;
    const auto a = s.doc.add(*flat(rect(36.036, -18.613, 59.316, 12.738)));
    const auto b = s.doc.add(*flat(rect(59.316, -18.613, 81.829, -1.503)));
    s.doc.setSelection({a, b});
    s.run.typed("Join");
    CHECK(s.breps().size() == 1);
    s.doc.setSelection({s.doc.objects()[0].id});
    s.run.typed("MergeAllCoplanarFaces");
    const ON_Brep* m = s.breps().empty() ? nullptr : s.breps()[0];
    CHECK(m && m->IsValid() && m->m_F.Count() == 1 && m->m_F[0].LoopCount() == 1);
    // Its outline: the L's six corners (the split point on the long edge is gone again).
    CHECK(m && m->m_V.Count() == 6 && m->m_E.Count() == 6);
}

TEST(join_srf_6_7_mixed_and_copy)
{
    Session s;
    auto ids = s.sides();
    const auto l1 = s.doc.add(ON_LineCurve(P(0, 20), P(5, 20))), l2 = s.doc.add(ON_LineCurve(P(5, 20), P(5, 25)));
    ids.push_back(l1);
    ids.push_back(l2);
    s.doc.setSelection(ids);
    s.run.typed("JoinCopy");
    size_t curves = 0;
    for (const auto& o : s.doc.objects()) curves += ON_Curve::Cast(o.geometry.get()) != nullptr;
    CHECK(curves == 3 && s.breps().size() == 5);  // originals kept: 2 lines + 4 sides; plus 1 curve, 1 polysurface
    CHECK(s.doc.selected().size() == 2);
}

TEST(join_srf_8_9_explode)
{
    Session s;
    std::string why;
    auto box = dn::extrudeCurve(rect(0, 0, 8, 5), ON_3dVector(0, 0, 3), true, 0.001, why);
    const auto id = s.doc.add(*box);
    s.doc.setSelection({id});
    ON_Xform turn;
    turn.Rotation(0.3, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    s.doc.replace(id, *box, &turn);  // give it a turned frame (geometry unchanged for the test)
    const ON_3dVector x = s.doc.find(id)->frame.xaxis;
    s.run.typed("Explode");
    CHECK(!s.doc.find(id) && s.breps().size() == 6 && s.doc.selected().size() == 6);
    bool keep = true;
    for (auto sid : s.doc.selected()) keep = keep && std::abs(s.doc.find(sid)->frame.xaxis * x - 1) < 1e-12;
    CHECK(keep);
    // A block with a hole: its top and bottom keep the hole.
    Session t;
    auto outer = rect(-10, -10, 10, 10);
    ON_ArcCurve hole(ON_Circle(P(0, 0), 4));
    auto faces = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, 0.001);
    auto block = dn::extrudeBrep(*faces.breps[0], ON_3dVector(0, 0, 5), 0.001);
    t.doc.setSelection({t.doc.add(*block)});
    t.run.typed("Explode");
    int holed = 0;
    for (const ON_Brep* b : t.breps()) holed += b->m_F[0].LoopCount() == 2;
    CHECK(holed == 2);
    // A single surface cannot be exploded.
    Session u;
    u.doc.setSelection({u.doc.add(*flat(rect(0, 0, 3, 3)))});
    u.run.typed("Explode");
    CHECK(u.said.find("only one face") != std::string::npos);
}

TEST(join_srf_10_11_undo_and_file)
{
    Session s;
    auto ids = s.sides();
    ids.push_back(s.doc.add(*flat(rect(0, 0, 8, 5, 0))));
    ids.push_back(s.doc.add(*flat(rect(0, 0, 8, 5, 3))));
    s.doc.setSelection(ids);
    s.run.typed("Join");
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_join_srf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* b = ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(back.objects().size() == 1 && b && b->IsValid() && b->IsSolid() && std::abs(dn::meshVolume(*b) - 120) < 1e-6);
    std::filesystem::remove(path);
    s.run.typed("Undo");
    CHECK(s.breps().size() == 6);
}

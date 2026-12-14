// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Dir, Flip, ShowDir, ShowDirOff (docs/commands/dir.md).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Direction.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Loft.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
};
bool same(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-9; }
dn::ObjectId addPlane(dn::Document& doc)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 10), true);
    ps->SetExtents(1, ON_Interval(0, 10), true);
    ON_Brep b;
    ON_Surface* s = ps;
    b.Create(s);
    return doc.add(b);
}
// The shown normal of the first face at its middle.
ON_3dVector faceNormal(const ON_Brep& b)
{
    const ON_BrepFace& f = b.m_F[0];
    ON_3dVector n = f.SurfaceOf()->NormalAt(f.SurfaceOf()->Domain(0).Mid(), f.SurfaceOf()->Domain(1).Mid());
    return f.m_bRev ? -n : n;
}
}  // namespace

TEST(dir_1_flip_line)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({l});
    s.type({"Flip"});
    CHECK(!s.run.active() && same(s.curve(l)->PointAtStart(), P(10, 0)) && same(s.curve(l)->PointAtEnd(), P(0, 0)));
    s.type({"Undo"});
    CHECK(same(s.curve(l)->PointAtStart(), P(0, 0)));
}

TEST(dir_2_flip_circle)
{
    Session s;
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 5)));
    const ON_3dVector before = s.curve(c)->TangentAt(s.curve(c)->Domain().Min());
    s.doc.setSelection({c});
    s.type({"Flip"});
    const ON_Curve* f = s.curve(c);
    CHECK(same(f->PointAtStart(), P(5, 0)));                                 // the start stays
    CHECK(f->TangentAt(f->Domain().Min()) * before < -0.999);                 // the other way round
}

TEST(dir_3_flip_surface)
{
    Session s;
    const auto pl = addPlane(s.doc);
    CHECK(faceNormal(*s.brep(pl)).z > 0.999);
    s.doc.setSelection({pl});
    s.type({"Flip"});
    CHECK(faceNormal(*s.brep(pl)).z < -0.999);
    ON_BoundingBox bb = s.brep(pl)->BoundingBox();
    CHECK(same(bb.m_min, P(0, 0)) && same(bb.m_max, P(10, 10)));  // the same shape
}

TEST(dir_4_solids_are_not_flipped)
{
    Session s;
    s.type({"Box", "0,0", "5,5", "5"});
    const auto box = s.doc.objects().back().id;
    const ON_3dVector n = faceNormal(*s.brep(box));
    s.doc.setSelection({box});
    s.type({"Flip"});
    CHECK(s.said.find("Solids keep their normals") != std::string::npos);
    CHECK(faceNormal(*s.brep(box)) * n > 0.999 && s.doc.undoName() != "Flip");  // nothing recorded
}

TEST(dir_5_click_turns_round_one_undo)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({l});
    s.type({"Dir"});
    CHECK(s.run.active() && s.run.prompt().pickCurve);
    s.run.input(dn::Input::pickedCurve(l, P(5, 0)));
    CHECK(same(s.curve(l)->PointAtStart(), P(10, 0)));
    s.run.input(dn::Input::pickedCurve(l, P(5, 0)));
    CHECK(same(s.curve(l)->PointAtStart(), P(0, 0)));
    s.run.input(dn::Input::pickedCurve(l, P(5, 0)));
    s.type({""});
    CHECK(!s.run.active() && same(s.curve(l)->PointAtStart(), P(10, 0)));
    s.type({"Undo"});  // the whole Dir at once
    CHECK(same(s.curve(l)->PointAtStart(), P(0, 0)));
}

TEST(dir_6_marks)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto pl = addPlane(s.doc);
    s.doc.setSelection({l, pl});
    s.type({"Dir"});
    const dn::Preview pv = s.run.preview(ON_3dPoint::UnsetPoint);
    std::size_t along = 0, normals = 0, small = 0;
    for (const auto& a : pv.arrows) {
        if (a.size < 1) ++small;
        else if (std::abs(a.dir.x) > 0.99) ++along;
        else if (std::abs(a.dir.z) > 0.99) ++normals;
    }
    CHECK(along == 8 && normals == 25 && small == 2);
    CHECK(pv.dots.size() == 1 && same(pv.dots[0], P(0, 0)));
}

TEST(dir_7_show_dir)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({l});
    s.type({"ShowDir", "SelNone", "Line", "0,5", "5,5"});
    CHECK(s.doc.showDir(l));
    s.type({"ShowDirOff"});
    CHECK(!s.doc.showDir(l) && !s.doc.canRedo());
}

TEST(dir_8_loft_follows_the_flipped_direction)
{
    // Two parallel lines running opposite ways twist a loft; flipping one straightens it.
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(10, 0, 5), P(0, 0, 5)));
    s.doc.setSelection({b});
    s.type({"Flip"});
    CHECK(same(s.curve(b)->PointAtStart(), P(0, 0, 5)) && same(s.curve(a)->PointAtStart(), P(0, 0)));
}

TEST(dir_9_file)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto pl = addPlane(s.doc);
    s.doc.setSelection({l, pl});
    s.type({"Flip"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_dir.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* c = ON_Curve::Cast(back.objects()[0].geometry.get());
    const auto* b = ON_Brep::Cast(back.objects()[1].geometry.get());
    CHECK(c && same(c->PointAtStart(), P(10, 0)) && b && faceNormal(*b).z < -0.999);
    std::filesystem::remove(path);
}

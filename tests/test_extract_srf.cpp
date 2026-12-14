// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtractSrf (docs/commands/extract_srf.md).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId box = 0;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        type({"Box", "0,0", "10,10", "5"});
        box = doc.objects().back().id;
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    // The face of the box whose middle is at `mid`.
    int face(const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(box);
        for (int i = 0; i < b->m_F.Count(); ++i) {
            const ON_BrepFace& f = b->m_F[i];
            if (f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid()).DistanceTo(mid) < 1e-9) return i;
        }
        return -1;
    }
    void pick(std::initializer_list<ON_3dPoint> mids)
    {
        // All faces found first: picking does not change the box until Enter.
        std::vector<int> fs;
        for (const auto& m : mids) fs.push_back(face(m));
        for (int f : fs) run.input(dn::Input::pickedFace(box, f, ON_3dPoint::UnsetPoint));
    }
    std::vector<const ON_Brep*> breps() const
    {
        std::vector<const ON_Brep*> v;
        for (const auto& o : doc.objects())
            if (const auto* b = ON_Brep::Cast(o.geometry.get())) v.push_back(b);
        return v;
    }
};
}  // namespace

TEST(extractsrf_1_top_of_a_box)
{
    Session s;
    s.type({"ExtractSrf"});
    CHECK(s.run.prompt().pickFaces);
    s.pick({P(5, 5, 5)});
    s.type({""});
    const auto bs = s.breps();
    CHECK(!s.run.active() && bs.size() == 2);
    CHECK(s.brep(s.box)->m_F.Count() == 5 && !s.brep(s.box)->IsSolid() && s.brep(s.box)->IsValid());
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1 && s.brep(sel[0])->m_F.Count() == 1);
    ON_BoundingBox bb;
    s.brep(sel[0])->GetTightBoundingBox(bb);
    CHECK(bb.m_min.DistanceTo(P(0, 0, 5)) < 1e-9 && bb.m_max.DistanceTo(P(10, 10, 5)) < 1e-9);
}

TEST(extractsrf_2_twice_drops_it)
{
    Session s;
    s.type({"ExtractSrf"});
    s.pick({P(5, 5, 5), P(5, 5, 5)});
    s.type({""});
    CHECK(!s.run.active() && s.breps().size() == 1 && s.brep(s.box)->IsSolid());
}

TEST(extractsrf_3_copy)
{
    Session s;
    s.type({"ExtractSrf", "Copy"});
    s.pick({P(5, 5, 5)});
    s.type({""});
    CHECK(s.breps().size() == 2 && s.brep(s.box)->IsSolid() && s.brep(s.box)->m_F.Count() == 6);
}

TEST(extractsrf_4_two_opposite_sides)
{
    Session s;
    s.type({"ExtractSrf"});
    s.pick({P(0, 5, 2.5), P(10, 5, 2.5)});
    s.type({""});
    CHECK(s.breps().size() == 3 && s.brep(s.box)->m_F.Count() == 4);
}

TEST(extractsrf_5_rest_falls_apart)
{
    // Take the top, bottom and two opposite sides: the two other sides no longer touch.
    Session s;
    s.type({"ExtractSrf"});
    s.pick({P(5, 5, 5), P(5, 5, 0), P(0, 5, 2.5), P(10, 5, 2.5)});
    s.type({""});
    int single = 0;
    for (const auto* b : s.breps()) single += b->m_F.Count() == 1;
    CHECK(s.breps().size() == 6 && single == 6);
}

TEST(extractsrf_6_single_surface)
{
    Session s;
    s.type({"ExtractSrf"});
    s.pick({P(5, 5, 5)});
    s.type({""});
    const auto top = s.doc.selected()[0];
    s.type({"ExtractSrf"});
    s.run.input(dn::Input::pickedFace(top, 0, ON_3dPoint::UnsetPoint));
    CHECK(s.said.find("single surface already") != std::string::npos);
}

TEST(extractsrf_7_layer_and_selection)
{
    Session s;
    const int layer = s.doc.addLayer({"Parts"});
    s.doc.setSelection({s.box});
    // Put the box on the layer (as a fresh object there).
    dn::Object o = s.doc.remove(s.box);
    o.layer = layer;
    s.doc.restore(o);
    s.type({"ExtractSrf"});
    s.pick({P(5, 5, 5)});
    s.type({""});
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1 && s.doc.find(sel[0])->layer == layer);
}

TEST(extractsrf_8_undo)
{
    Session s;
    s.type({"ExtractSrf"});
    s.pick({P(5, 5, 5)});
    s.type({"", "Undo"});
    CHECK(s.breps().size() == 1 && s.brep(s.box)->IsSolid());
}

TEST(extractsrf_9_file)
{
    Session s;
    s.type({"ExtractSrf"});
    s.pick({P(5, 5, 5)});
    s.type({""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_extractsrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int faces = 0, valid = 0;
    for (const auto& ob : back.objects())
        if (const auto* b = ON_Brep::Cast(ob.geometry.get())) faces += b->m_F.Count(), valid += b->IsValid();
    CHECK(faces == 6 && valid == 2);
    std::filesystem::remove(path);
}

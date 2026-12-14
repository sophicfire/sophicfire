// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtrudeSrf (docs/commands/extrude_srf.md, section 6).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ExtrudeSrf.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

ON_PolylineCurve square(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_3dPointArray pts;
    pts.Append(P(x0, y0, z));
    pts.Append(P(x1, y0, z));
    pts.Append(P(x1, y1, z));
    pts.Append(P(x0, y1, z));
    pts.Append(P(x0, y0, z));
    return ON_PolylineCurve(pts);
}

// Flat faces from these curves (as PlanarSrf makes them), normals up.
std::vector<std::unique_ptr<ON_Brep>> flat(std::initializer_list<const ON_Curve*> curves)
{
    return std::move(dn::planarSurfaces(std::vector<const ON_Curve*>(curves), ON_3dVector::ZAxis, 0.001).breps);
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId add(const ON_Geometry& g) { return doc.add(g); }
    dn::ObjectId addSquare()
    {
        const ON_PolylineCurve sq = square(0, 0, 10, 10);
        return add(*flat({&sq})[0]);
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    // The single selected result.
    const ON_Brep* result() const
    {
        const auto sel = doc.selected();
        return sel.size() == 1 ? brep(sel[0]) : nullptr;
    }
    size_t breps() const
    {
        size_t n = 0;
        for (const auto& o : doc.objects()) n += ON_Brep::Cast(o.geometry.get()) != nullptr;
        return n;
    }
};

ON_BoundingBox box(const ON_Brep& b)
{
    ON_BoundingBox bb;
    b.GetTightBoundingBox(bb);
    return bb;
}

// Every face's normal points out of the solid: a point a little along it is outside the box of the
// solid or (for the side faces of a box-like solid) the volume sign is positive.
bool outward(const ON_Brep& b) { return dn::meshVolume(b) > 0; }
}  // namespace

TEST(extrudesrf_1_square_up)
{
    Session s;
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf"});
    CHECK(s.run.active() && s.run.prompt().text == "Extrusion distance");
    s.type({"5"});
    const ON_Brep* b = s.result();
    CHECK(!s.run.active() && b && b->IsSolid() && b->IsValid() && b->m_F.Count() == 6);
    CHECK(b && std::abs(dn::untrimmedVolume(*b) - 500) < 1e-6);
    CHECK(b && box(*b).m_max.DistanceTo(P(10, 10, 5)) < 1e-9);
    CHECK(s.breps() == 2);  // the surface is kept
    CHECK(s.said.find("1 solid made.") != std::string::npos);  // batch 28B: says what was made
}

TEST(extrudesrf_2_negative)
{
    Session s;
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf", "-5"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - 500) < 1e-6 && outward(*b));
    CHECK(b && box(*b).m_min.DistanceTo(P(0, 0, -5)) < 1e-9 && std::abs(box(*b).m_max.z) < 1e-9);
}

TEST(extrudesrf_3_both_sides)
{
    Session s;
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf", "BothSides", "5"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - 1000) < 1e-6);
    CHECK(b && std::abs(box(*b).m_min.z + 5) < 1e-9 && std::abs(box(*b).m_max.z - 5) < 1e-9);
}

TEST(extrudesrf_4_face_with_a_hole)
{
    Session s;
    const ON_PolylineCurve outer = square(0, 0, 10, 10);
    const ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
    auto faces = flat({&outer, &hole});
    CHECK(faces.size() == 1);
    s.doc.setSelection({s.add(*faces[0])});
    s.type({"ExtrudeSrf", "5"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && b->m_F.Count() == 7);  // 4 outer walls, hole wall, top, bottom
    CHECK(b && near(dn::meshVolume(*b), 5 * (100 - 4 * ON_PI), 0.005));
}

TEST(extrudesrf_5_curved_surface)
{
    Session s;
    s.type({"SrfPt", "0,0,0", "10,0,2", "10,10,0", "0,10,3"});
    const dn::ObjectId srf = s.doc.objects().back().id;
    s.doc.setSelection({srf});
    s.type({"ExtrudeSrf", "3"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && outward(*b));
    // Straight up (the Top plane's normal): the volume is the area seen from above times the height.
    CHECK(b && near(dn::meshVolume(*b), 300, 0.01));
    CHECK(b && std::abs(box(*b).m_max.z - 6) < 0.01);
}

TEST(extrudesrf_6_two_joined_faces)
{
    Session s;
    const ON_PolylineCurve a = square(0, 0, 10, 10), c = square(10, 0, 20, 5);
    auto faces = flat({&a, &c});
    CHECK(faces.size() == 2);
    auto joined = dn::joinBreps({faces[0].get(), faces[1].get()}, 0.001);
    CHECK(joined.breps.size() == 1);
    s.doc.setSelection({s.add(*joined.breps[0])});
    s.type({"ExtrudeSrf", "4"});
    const ON_Brep* b = s.result();
    // 2 bottom + 2 top + 7 walls round the L outline (its long bottom side is two edges, one per face);
    // none along the stretch the faces share.
    CHECK(b && b->IsSolid() && b->IsValid());
    CHECK(b && near(dn::meshVolume(*b), 4 * 150, 1e-6));
    int walls = 0;
    if (b)
        for (int i = 0; i < b->m_F.Count(); ++i) {
            ON_Plane pl;
            walls += b->m_F[i].IsPlanar(&pl, 1e-6) && std::abs(pl.zaxis.z) < 1e-9;
        }
    CHECK(walls == 7 && b && b->m_F.Count() == 11);
}

TEST(extrudesrf_7_walls_only)
{
    Session s;
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf", "Solid", "5", "ExtrudeSrf"});
    // Solid=No is remembered for the next run; put it back afterwards.
    const ON_Brep* b = s.result();
    CHECK(b && !b->IsSolid() && b->IsValid() && b->m_F.Count() == 4);
    CHECK(s.run.prompt().options.size() >= 3 && s.run.prompt().options[2].value == "No");
    s.type({"Solid", "5"});
    CHECK(s.result() && s.result()->IsSolid());
}

TEST(extrudesrf_8_delete_input)
{
    Session s;
    const dn::ObjectId srf = s.addSquare();
    s.doc.setSelection({srf});
    s.type({"ExtrudeSrf", "DeleteInput", "5"});
    CHECK(!s.doc.find(srf) && s.breps() == 1 && s.result() && s.result()->IsSolid());
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf"});
    CHECK(s.run.prompt().options.back().value == "No");  // starts from No each time
    s.run.input(dn::Input::escape());
}

TEST(extrudesrf_9_face_of_a_box)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const dn::ObjectId bx = s.doc.objects().back().id;
    const ON_Brep* before = s.brep(bx);
    int top = -1;
    for (int i = 0; i < before->m_F.Count(); ++i) {
        const ON_BrepFace& f = before->m_F[i];
        if (f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid()).DistanceTo(P(5, 5, 10)) < 1e-9) top = i;
    }
    CHECK(top >= 0);
    s.run.start("ExtrudeSrf", "face");
    CHECK(s.run.prompt().pickFaces);
    s.run.input(dn::Input::pickedFace(bx, top, ON_3dPoint::UnsetPoint));
    s.type({"", "2"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - 200) < 1e-6 && outward(*b));
    CHECK(b && box(*b).m_min.DistanceTo(P(0, 0, 10)) < 1e-9 && box(*b).m_max.DistanceTo(P(10, 10, 12)) < 1e-9);
    CHECK(s.breps() == 2 && s.brep(bx)->IsSolid() && s.brep(bx)->m_F.Count() == 6);  // the box is unchanged
}

TEST(extrudesrf_10_slanted_direction)
{
    Session s;
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf", "Direction", "0,0,0", "1,0,1"});
    char d[32];
    std::snprintf(d, sizeof d, "%.12f", 5 * std::sqrt(2.0));
    s.run.typed(d);
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && outward(*b));
    CHECK(b && near(dn::meshVolume(*b), 500, 1e-6));  // base 100 times upright height 5
    CHECK(b && box(*b).m_max.DistanceTo(P(15, 10, 5)) < 1e-6);
}

TEST(extrudesrf_11_zero_and_solids)
{
    Session s;
    s.doc.setSelection({s.addSquare()});
    s.type({"ExtrudeSrf", "0"});
    CHECK(s.run.active() && s.said.find("must not be zero") != std::string::npos);
    s.run.input(dn::Input::escape());
    s.type({"Box", "20,0", "30,10", "5"});
    s.doc.setSelection({s.doc.objects().back().id});
    s.type({"ExtrudeSrf"});
    CHECK(!s.run.active() && s.said.find("Closed solids cannot be extruded") != std::string::npos);
}

TEST(extrudesrf_12_undo_and_file)
{
    Session s;
    const ON_PolylineCurve outer = square(0, 0, 10, 10);
    const ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
    s.doc.setSelection({s.add(*flat({&outer, &hole})[0])});
    s.type({"ExtrudeSrf", "5", "Undo"});
    CHECK(s.breps() == 1);
    s.type({"Redo"});
    CHECK(s.breps() == 2);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_extrudesrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int solids = 0;
    double volume = 0;
    for (const auto& ob : back.objects())
        if (const auto* b = ON_Brep::Cast(ob.geometry.get()); b && b->IsValid() && b->IsSolid()) ++solids, volume = dn::meshVolume(*b);
    CHECK(solids == 1 && near(volume, 5 * (100 - 4 * ON_PI), 0.005));
    std::filesystem::remove(path);
}

TEST(extrudesrf_planar_normal)
{
    const ON_PolylineCurve a = square(0, 0, 10, 10);
    auto f = flat({&a});
    auto n = dn::planarNormal(*f[0], 0.001);
    CHECK(n && n->z > 0.999);
    f[0]->Flip();
    n = dn::planarNormal(*f[0], 0.001);
    CHECK(n && n->z < -0.999);
}

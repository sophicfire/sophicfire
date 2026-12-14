// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Split, Isocurve (docs/commands/split_isocurve.md, section 5).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
double area(const ON_Brep& b) { return dn::meshBrep(b).area(); }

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
    dn::ObjectId last() const { return doc.objects().back().id; }
    dn::ObjectId flat10()  // an untrimmed 10 x 10 surface in the Top plane
    {
        type({"SrfPt", "0,0,0", "10,0,0", "10,10,0", "0,10,0"});
        return last();
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    // Starts Split, Isocurve on face `face` of `id`, with the direction set to `dir` ("U", "V", "Both").
    void begin(dn::ObjectId id, int face, const char* dir)
    {
        run.start("Split", "Isocurve");
        run.input(dn::Input::pickedFace(id, face, ON_3dPoint::UnsetPoint));
        for (int i = 0; i < 3 && run.prompt().options[0].value != dir; ++i) type({"Direction"});
        isoObject = id, isoFace = face;
    }
    void at(const ON_3dPoint& p) { run.input(dn::Input::pickedFace(isoObject, isoFace, p)); }
    std::vector<const ON_Brep*> selectedBreps() const
    {
        std::vector<const ON_Brep*> v;
        for (auto id : doc.selected())
            if (const auto* b = brep(id)) v.push_back(b);
        return v;
    }
    std::vector<double> areas() const
    {
        std::vector<double> a;
        for (const auto* b : selectedBreps()) a.push_back(area(*b));
        std::sort(a.begin(), a.end());
        return a;
    }
    dn::ObjectId isoObject = 0;
    int isoFace = 0;
};
}  // namespace

TEST(splitiso_1_flat_one_line)
{
    Session s;
    const auto id = s.flat10();
    s.begin(id, 0, "U");
    CHECK(s.run.prompt().hoverFace && !s.run.prompt().pickFaces);  // a point prompt: snaps work
    s.at(P(3, 5));
    s.type({""});
    const auto bs = s.selectedBreps();
    CHECK(bs.size() == 2);
    for (const auto* b : bs) CHECK(b->IsValid() && b->FaceIsSurface(0));  // untrimmed pieces
    const auto a = s.areas();
    CHECK(a.size() == 2 && near(a[0], 30, 1e-9) && near(a[1], 70, 1e-9));
}

TEST(splitiso_2_both)
{
    Session s;
    const auto id = s.flat10();
    s.begin(id, 0, "Both");
    s.at(P(3, 5));
    s.type({""});
    const auto a = s.areas();
    CHECK(a.size() == 4 && near(a[0], 15, 1e-9) && near(a[1], 15, 1e-9) && near(a[2], 35, 1e-9) && near(a[3], 35, 1e-9));
}

TEST(splitiso_3_two_lines)
{
    Session s;
    const auto id = s.flat10();
    s.begin(id, 0, "U");
    s.at(P(3, 5));
    s.at(P(7, 2));
    s.type({""});
    const auto a = s.areas();
    CHECK(a.size() == 3 && near(a[0], 30, 1e-9) && near(a[1], 30, 1e-9) && near(a[2], 40, 1e-9));
}

TEST(splitiso_4_face_with_a_hole)
{
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    const ON_PolylineCurve outer(pts);
    const ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
    auto faces = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, 0.001);
    const auto id = s.doc.add(*faces.breps[0]);
    // The line x = 5 through the hole's centre: lines of constant u when u runs along x on this plane.
    const ON_BrepFace& f = s.brep(id)->m_F[0];
    const ON_3dVector du = f.SurfaceOf()->PointAt(f.Domain(0).Max(), f.Domain(1).Mid()) -
                           f.SurfaceOf()->PointAt(f.Domain(0).Min(), f.Domain(1).Mid());
    s.begin(id, 0, std::abs(du.x) > std::abs(du.y) ? "U" : "V");
    s.at(P(5, 1));
    s.type({""});
    const auto bs = s.selectedBreps();
    CHECK(bs.size() == 2);
    for (const auto* b : bs) CHECK(b->IsValid() && near(area(*b), (100 - 4 * ON_PI) / 2, 0.01));
    double total = 0;
    for (const auto* b : bs) total += area(*b);
    const double whole = area(*faces.breps[0]);
    CHECK(near(total, whole, 1e-9));
}

TEST(splitiso_5_cylinder)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    s.doc.setSelection({s.last()});
    s.type({"ExtrudeCrv", "10"});
    const auto id = s.last();
    CHECK(s.brep(id) && s.brep(id)->m_F.Count() == 1 && s.brep(id)->m_F[0].SurfaceOf()->IsClosed(0));
    // Along the axis: lines of constant u (the circle's direction is u).
    s.begin(id, 0, "U");
    s.at(P(5, 0, 5));
    s.type({""});
    auto bs = s.selectedBreps();
    CHECK(bs.size() == 1 && bs[0]->IsValid() && near(area(*bs[0]), 100 * ON_PI, 0.01));  // one piece, seam moved
    CHECK(s.said.find("seam was moved") != std::string::npos);
    s.begin(id, 0, "U");
    s.at(P(5, 0, 5));
    s.at(P(-5, 0, 5));
    s.type({""});
    bs = s.selectedBreps();
    CHECK(bs.size() == 2);
    for (const auto* b : bs) CHECK(b->IsValid() && near(area(*b), 50 * ON_PI, 0.01));
}

TEST(splitiso_6_face_of_a_box)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    int top = -1;
    for (int i = 0; i < s.brep(id)->m_F.Count(); ++i) {
        ON_Plane pl;
        if (s.brep(id)->m_F[i].IsPlanar(&pl, 1e-9) && std::abs(pl.origin.z - 10) < 1e-9 && std::abs(pl.zaxis.z) > 0.5) top = i;
    }
    CHECK(top >= 0);
    s.begin(id, top, "U");
    s.at(P(4, 5, 10));
    s.type({""});
    const auto* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid() && b->m_F.Count() == 7);
    CHECK(s.doc.selected().size() == 1 && s.doc.selected()[0] == id);
}

TEST(splitiso_7_freeform_pieces_lie_on_it)
{
    Session s;
    s.type({"SrfPt", "0,0,0", "10,0,2", "10,10,0", "0,10,3"});
    const auto id = s.last();
    const std::unique_ptr<ON_Brep> original(new ON_Brep(*s.brep(id)));
    s.begin(id, 0, "V");
    s.at(original->m_F[0].PointAt(0.3, 0.6));
    s.type({""});
    const auto bs = s.selectedBreps();
    CHECK(bs.size() == 2);
    double worst = 0;
    for (const auto* b : bs) {
        CHECK(b->IsValid() && b->FaceIsSurface(0));
        const ON_Surface* ps = b->m_F[0].SurfaceOf();
        for (int i = 0; i <= 4; ++i)
            for (int j = 0; j <= 4; ++j) {
                const ON_3dPoint q = ps->PointAt(ps->Domain(0).ParameterAt(i / 4.0), ps->Domain(1).ParameterAt(j / 4.0));
                double u, v;
                worst = std::max(worst, dn::nearestOnSurface(*original->m_F[0].SurfaceOf(), q, u, v));
            }
    }
    CHECK(worst < 1e-9);
    double total = 0;
    for (const auto* b : bs) total += area(*b);
    CHECK(near(total, area(*original), 1e-3));
}

TEST(splitiso_8_options_and_undo)
{
    Session s;
    const auto id = s.flat10();
    s.begin(id, 0, "U");
    s.type({"Toggle"});
    CHECK(s.run.prompt().options[0].value == "V");
    s.type({"Direction"});
    CHECK(s.run.prompt().options[0].value == "Both");
    s.type({"Toggle"});
    CHECK(s.run.prompt().options[0].value == "Both");  // Both stays Both
    s.type({"Direction"});
    CHECK(s.run.prompt().options[0].value == "U");
    // The preview: the line under the cursor, then also the ones chosen.
    CHECK(s.run.preview(P(3, 5)).curves.size() == 1);
    s.at(P(3, 5));
    CHECK(s.run.preview(P(6, 5)).curves.size() == 2);
    s.at(P(6, 5));
    s.type({"Undo"});
    CHECK(s.run.preview(P(8, 5)).curves.size() == 2);
    s.type({""});
    CHECK(s.areas().size() == 2);  // only the first line was used
    // Remembered for next time.
    s.run.start("Split", "Isocurve");
    s.run.input(dn::Input::pickedFace(id, 0, ON_3dPoint::UnsetPoint));
    CHECK(s.run.prompt().options[0].value == "U");
    s.run.input(dn::Input::escape());
}

TEST(splitiso_9_undo_and_file)
{
    Session s;
    const auto id = s.flat10();
    s.begin(id, 0, "Both");
    s.at(P(3, 5));
    s.type({""});
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 1 && s.brep(id)->m_F.Count() == 1 && near(area(*s.brep(id)), 100, 1e-9));
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_splitiso.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    double total = 0;
    for (const auto& o : back.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) valid += b->IsValid(), total += area(*b);
    CHECK(valid == 4 && near(total, 100, 1e-9));
    std::filesystem::remove(path);
}

TEST(splitiso_snapped_point)
{
    // Asked for after trying it (2026-11-08): object snaps give the point, e.g. Mid of an edge, or a
    // point object; the line goes through the surface's nearest point to it.
    Session s;
    const auto id = s.flat10();
    s.begin(id, 0, "U");
    s.run.input(dn::Input::picked(P(5, 0)));      // Mid of the bottom edge
    s.run.input(dn::Input::picked(P(8, 4, 3)));   // a point above the surface
    s.type({""});
    const auto a = s.areas();
    CHECK(a.size() == 3 && near(a[0], 20, 1e-9) && near(a[1], 30, 1e-9) && near(a[2], 50, 1e-9));
}

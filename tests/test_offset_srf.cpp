// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetSrf (docs/commands/offset_srf.md, section 5).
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
    dn::ObjectId flat10()
    {
        type({"SrfPt", "0,0,0", "10,0,0", "10,10,0", "0,10,0"});
        return last();
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    const ON_Brep* result() const
    {
        const auto sel = doc.selected();
        return sel.size() == 1 ? brep(sel[0]) : nullptr;
    }
    // Offset the surfaces with these inputs after selecting them.
    void offset(const std::vector<dn::ObjectId>& ids, std::initializer_list<const char*> in)
    {
        doc.setSelection(ids);
        type({"OffsetSrf"});
        type(in);
    }
    // Solid is remembered between runs: set it as wanted before the distance.
    void solid(bool on)
    {
        if (!run.active() || run.prompt().options.size() < 2) return;
        if ((run.prompt().options[1].value == "Yes") != on) type({"Solid"});
    }
    // Puts Solid back to No for the tests after this one.
    void resetSolid(dn::ObjectId any)
    {
        offset({any}, {});
        solid(false);
        run.input(dn::Input::escape());
    }
};

ON_BoundingBox box(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}
// The front normal of a single face at its middle.
ON_3dVector front(const ON_Brep& b)
{
    const ON_BrepFace& f = b.m_F[0];
    ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
    return f.m_bRev ? -n : n;
}
}  // namespace

TEST(offsetsrf_1_plane_up)
{
    Session s;
    const auto id = s.flat10();
    CHECK(front(*s.brep(id)).z > 0.99);
    s.offset({id}, {});
    s.solid(false);
    s.type({"3"});
    const ON_Brep* b = s.result();
    ON_Plane pl;
    CHECK(b && b->IsValid() && b->m_F[0].IsPlanar(&pl, 1e-12));
    CHECK(b && std::abs(box(*b).m_min.z - 3) < 1e-12 && std::abs(box(*b).m_max.z - 3) < 1e-12);
    CHECK(b && near(box(*b).Diagonal().x, 10, 1e-12) && front(*b).z > 0.99);
}

TEST(offsetsrf_2_negative_and_flip)
{
    Session s;
    const auto id = s.flat10();
    s.offset({id}, {});
    s.solid(false);
    s.type({"-3"});
    CHECK(s.result() && std::abs(box(*s.result()).m_max.z + 3) < 1e-12);
    s.offset({id}, {"FlipAll"});
    s.solid(false);
    s.type({"3"});
    CHECK(s.result() && std::abs(box(*s.result()).m_max.z + 3) < 1e-12);
}

TEST(offsetsrf_3_solid)
{
    Session s;
    const auto id = s.flat10();
    s.offset({id}, {});
    s.solid(true);
    s.type({"3"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && std::abs(dn::untrimmedVolume(*b) - 300) < 1e-9);
    s.offset({id}, {});
    CHECK(s.run.prompt().options[1].value == "Yes");  // remembered
    s.solid(false);
    s.run.input(dn::Input::escape());
}

TEST(offsetsrf_4_solid_both_sides)
{
    Session s;
    const auto id = s.flat10();
    s.offset({id}, {"BothSides"});
    s.solid(true);
    s.type({"3"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - 600) < 1e-9);
    CHECK(b && std::abs(box(*b).m_min.z + 3) < 1e-9 && std::abs(box(*b).m_max.z - 3) < 1e-9);
    s.resetSolid(id);
}

TEST(offsetsrf_5_holed_plane_solid)
{
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    const ON_PolylineCurve outer(pts);
    const ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
    auto faces = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, 0.001);
    const auto id = s.doc.add(*faces.breps[0]);
    s.offset({id}, {});
    s.solid(true);
    s.type({"2"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && near(dn::meshVolume(*b), 2 * (100 - 4 * ON_PI), 0.01));
    s.offset({id}, {});
    s.solid(false);
    s.run.input(dn::Input::escape());
}

namespace {
// A cylinder surface, radius 5, height 10, round the z axis; and which way (+1 out, -1 in) it faces.
dn::ObjectId tube(Session& s, double& outward)
{
    s.type({"Circle", "0,0", "5"});
    s.doc.setSelection({s.last()});
    s.type({"ExtrudeCrv", "10"});
    const auto id = s.last();
    const ON_BrepFace& f = s.brep(id)->m_F[0];
    const ON_3dPoint p = f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid());
    outward = front(*s.brep(id)) * ON_3dVector(p.x, p.y, 0) > 0 ? 1 : -1;
    return id;
}
}  // namespace

TEST(offsetsrf_6_cylinder_exact)
{
    Session s;
    double out = 1;
    const auto id = tube(s, out);
    s.offset({id}, {});
    s.solid(false);
    s.type({out > 0 ? "1" : "-1"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsValid());
    double worst = 0;
    if (b) {
        const ON_Surface* srf = b->m_F[0].SurfaceOf();
        for (int i = 0; i <= 8; ++i)
            for (int j = 0; j <= 8; ++j) {
                const ON_3dPoint q = srf->PointAt(srf->Domain(0).ParameterAt(i / 8.0), srf->Domain(1).ParameterAt(j / 8.0));
                worst = std::max(worst, std::abs(std::hypot(q.x, q.y) - 6));
            }
    }
    CHECK(worst < 1e-9);
}

TEST(offsetsrf_7_too_far_inwards)
{
    Session s;
    double out = 1;
    const auto id = tube(s, out);
    s.offset({id}, {});
    s.solid(false);
    s.type({out > 0 ? "-6" : "6"});
    // Card 34D: nothing made ends the command (it used to wait for another distance), saying why.
    CHECK(!s.run.active() && s.said.find("bend radius") != std::string::npos);
    CHECK(s.doc.objects().size() == 2);  // the circle and the tube only
}

TEST(offsetsrf_8_hollow_sphere)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    const auto id = s.last();
    s.offset({id}, {});
    s.solid(true);
    s.type({"1"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && b->m_F.Count() == 2);
    CHECK(b && near(dn::meshVolume(*b), 4.0 / 3 * ON_PI * (1331 - 1000), 0.01));
    s.offset({id}, {});
    s.solid(false);
    s.run.input(dn::Input::escape());
}

TEST(offsetsrf_9_freeform_within_tolerance)
{
    Session s;
    s.type({"SrfPt", "0,0,0", "10,0,2", "10,10,0", "0,10,3"});
    const auto id = s.last();
    s.offset({id}, {});
    s.solid(false);
    s.type({"2"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsValid());
    double worst = 0;
    if (b) {
        const ON_Surface* o = b->m_F[0].SurfaceOf();
        const ON_Surface* src = s.brep(id)->m_F[0].SurfaceOf();
        for (int i = 0; i <= 10; ++i)
            for (int j = 0; j <= 10; ++j) {
                const ON_3dPoint q = o->PointAt(o->Domain(0).ParameterAt(i / 10.0), o->Domain(1).ParameterAt(j / 10.0));
                double u, v;
                worst = std::max(worst, std::abs(dn::nearestOnSurface(*src, q, u, v) - 2));
            }
    }
    CHECK(worst < s.doc.absoluteTolerance());
}

TEST(offsetsrf_10_delete_input_and_two)
{
    Session s;
    const auto a = s.flat10();
    s.type({"SrfPt", "20,0,0", "30,0,0", "30,10,0", "20,10,0"});
    const auto b = s.last();
    s.offset({a, b}, {"DeleteInput"});
    s.solid(false);
    s.type({"1"});
    CHECK(!s.brep(a) && !s.brep(b) && s.doc.selected().size() == 2);
    for (auto id : s.doc.selected()) CHECK(std::abs(box(*s.brep(id)).m_max.z - 1) < 1e-12);
}

TEST(offsetsrf_11_undo_and_file)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    const auto id = s.last();
    s.offset({id}, {});
    s.solid(true);
    s.type({"1"});
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_offsetsrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int solids = 0;
    for (const auto& o : back.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && b->IsValid() && b->IsSolid()) ++solids;
    CHECK(solids == 2);  // the sphere and the shell
    std::filesystem::remove(path);
    s.offset({id}, {});
    s.solid(false);
    s.run.input(dn::Input::escape());
}

TEST(offsetsrf_tube_solid_walls)
{
    // A curved surface thickened: side walls (rings) join the two cylinders.
    Session s;
    double out = 1;
    const auto id = tube(s, out);
    s.offset({id}, {});
    s.solid(true);
    s.type({out > 0 ? "1" : "-1"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsSolid() && b->IsValid() && b->m_F.Count() == 4);
    CHECK(b && near(dn::meshVolume(*b), ON_PI * (36 - 25) * 10, 0.01));
    s.resetSolid(id);
}

TEST(offsetsrf_trimmed_curved)
{
    // A curved surface with a round hole (trimmed), offset and thickened: the hole goes along.
    Session s;
    s.type({"SrfPt", "0,0,0", "10,0,2", "10,10,0", "0,10,3"});
    const auto id = s.last();
    const auto ci = s.doc.add(ON_ArcCurve(ON_Circle(P(5, 5, 20), 2)));
    s.doc.setSelection({ci});
    s.type({"Trim"});
    s.run.input(dn::Input::pickedFace(id, 0, s.brep(id)->m_F[0].PointAt(0.5, 0.5)));
    s.type({""});
    CHECK(s.brep(id)->m_L.Count() == 2);  // trimmed with a hole
    s.offset({id}, {});
    s.solid(false);
    s.type({"1"});
    const ON_Brep* b = s.result();
    CHECK(b && b->IsValid() && b->m_L.Count() == 2);
    double worst = 0;
    if (b)
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = b->m_E[ei];
            for (int k = 0; k <= 8; ++k) {
                double u, v;
                worst = std::max(worst, std::abs(dn::nearestOnSurface(*s.brep(id)->m_F[0].SurfaceOf(),
                                                                     e.PointAt(e.Domain().ParameterAt(k / 8.0)), u, v) - 1));
            }
        }
    CHECK(worst < s.doc.absoluteTolerance());  // the edges lie at distance 1 too
    s.offset({id}, {});
    s.solid(true);
    s.type({"1"});
    CHECK(s.result() && s.result()->IsSolid() && s.result()->IsValid());
    s.resetSolid(id);
}

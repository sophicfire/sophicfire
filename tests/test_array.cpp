// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Array, ArrayPolar, ArrayLinear (docs/commands/array.md).
#include <cmath>
#include <filesystem>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> cylinder(const ON_3dPoint& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(base, ON_3dVector(0, 0, 1)), r)), ON_3dVector(0, 0, h), true,
                            kTol, why);
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId addSelected(const ON_Geometry& g)
    {
        const dn::ObjectId id = doc.add(g);
        doc.setSelection({id});
        return id;
    }
    // Lower corners of every object's bounding box.
    std::vector<ON_3dPoint> mins() const
    {
        std::vector<ON_3dPoint> v;
        for (const auto& o : doc.objects()) v.push_back(o.geometry->BoundingBox().m_min);
        return v;
    }
    std::vector<ON_3dPoint> centers() const
    {
        std::vector<ON_3dPoint> v;
        for (const auto& o : doc.objects()) v.push_back(o.geometry->BoundingBox().Center());
        return v;
    }
};
bool has(const std::vector<ON_3dPoint>& v, const ON_3dPoint& q, double eps = 1e-6)
{
    for (const auto& p : v)
        if (p.DistanceTo(q) < eps) return true;
    return false;
}
}  // namespace

TEST(array_1_rect_spacings)
{
    Session s;
    const auto id = s.addSelected(*box(0, 0, 0, 2, 2, 2));
    s.type({"Array", "3", "2", "1", "10", "20", ""});
    CHECK(!s.run.active() && s.doc.objects().size() == 6);
    const auto m = s.mins();
    bool all = true;
    for (double x : {0, 10, 20})
        for (double y : {0, 20}) all = all && has(m, P(x, y));
    CHECK(all);
    CHECK(s.doc.find(id)->geometry->BoundingBox().m_min == P(0, 0, 0));  // the original stays
    CHECK(s.doc.selected().size() == 6);                                  // originals and copies selected
}

TEST(array_2_rect_unit_cell)
{
    Session s;
    s.addSelected(*box(0, 0, 0, 2, 2, 2));
    s.type({"Array", "3", "2", "1", "0,0", "10,20", ""});
    const auto m = s.mins();
    CHECK(s.doc.objects().size() == 6 && has(m, P(20, 20)) && has(m, P(10, 0)));
}

TEST(array_3_rect_z_and_options)
{
    Session s;
    s.addSelected(*box(0, 0, 0, 2, 2, 2));
    s.type({"Array", "3", "2", "2", "10", "20", "5"});
    CHECK(s.run.active());  // waits at the preview
    s.type({"XNumber", "4", ""});
    const auto m = s.mins();
    CHECK(s.doc.objects().size() == 16 && has(m, P(30, 20, 5)) && has(m, P(0, 0, 5)));
}

TEST(array_4_polar_full_turn)
{
    Session s;
    s.addSelected(*cylinder(P(10, 0), 1, 2));
    s.type({"ArrayPolar", "0,0", "6", "", ""});
    const auto c = s.centers();
    bool ring = c.size() == 6;
    for (int k = 0; ring && k < 6; ++k)
        ring = has(c, P(10 * std::cos(k * ON_PI / 3), 10 * std::sin(k * ON_PI / 3), 1), 1e-6);
    CHECK(ring);
}

TEST(array_5_polar_fill_and_no_rotate)
{
    Session s;
    s.addSelected(ON_LineCurve(P(10, 0), P(12, 0)));
    s.type({"ArrayPolar", "0,0", "4", "90", "Rotate", ""});
    CHECK(s.doc.objects().size() == 4);
    bool level = true;  // copies keep their direction (along x) and only move
    std::vector<ON_3dPoint> mids;
    for (const auto& o : s.doc.objects()) {
        const auto* l = ON_LineCurve::Cast(o.geometry.get());
        level = level && l && std::abs(l->m_line.Direction().y) < 1e-9 && std::abs(l->m_line.Length() - 2) < 1e-9;
        mids.push_back(l ? l->m_line.PointAt(0.5) : ON_3dPoint::UnsetPoint);
    }
    CHECK(level);
    // Middles 30 degrees apart round the centre.
    CHECK(has(mids, P(11 * std::cos(ON_PI / 6), 11 * std::sin(ON_PI / 6))) && has(mids, P(0, 11)));
    // With Rotate on (the default again in a new run), StepAngle 45 for 4 items fills 135.
    Session t;
    t.addSelected(ON_LineCurve(P(10, 0), P(12, 0)));
    t.type({"ArrayPolar", "0,0", "4", "", "StepAngle", "45", ""});
    std::vector<ON_3dPoint> ends;
    for (const auto& o : t.doc.objects()) ends.push_back(ON_LineCurve::Cast(o.geometry.get())->m_line.from);
    CHECK(ends.size() == 4 && has(ends, P(10 * std::cos(3 * ON_PI / 4), 10 * std::sin(3 * ON_PI / 4))));
}

TEST(array_6_7_linear_and_remembered_count)
{
    Session s;
    s.addSelected(ON_LineCurve(P(0, 0), P(1, 0)));
    s.type({"ArrayLinear", "5", "0,0", "3,4"});
    CHECK(!s.run.active() && s.doc.objects().size() == 5 && has(s.mins(), P(12, 16)));
    Session t;
    t.addSelected(ON_LineCurve(P(0, 0), P(1, 0)));
    t.type({"ArrayLinear", "", "0,0", "1,1"});  // Enter keeps last time's 5
    CHECK(t.doc.objects().size() == 5);
}

TEST(array_8_polar_in_front_plane)
{
    Session s;
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)));  // Front
    s.addSelected(ON_LineCurve(P(10, 0), P(12, 0)));
    s.type({"ArrayPolar", "0,0", "4", "", ""});
    bool inPlane = s.doc.objects().size() == 4;
    std::vector<ON_3dPoint> starts;
    for (const auto& o : s.doc.objects()) {
        const auto& l = ON_LineCurve::Cast(o.geometry.get())->m_line;
        inPlane = inPlane && std::abs(l.from.y) < 1e-9 && std::abs(l.to.y) < 1e-9;
        starts.push_back(l.from);
    }
    CHECK(inPlane && has(starts, P(0, 0, 10)) && has(starts, P(-10, 0, 0)));
}

TEST(array_9_ring_of_holes)
{
    Session s;
    auto disk = cylinder(P(0, 0), 20, 5);
    s.addSelected(*cylinder(P(12, 0, -1), 2, 7));
    s.type({"ArrayPolar", "0,0", "6", "", ""});
    std::vector<const ON_Brep*> holes;
    for (const auto& o : s.doc.objects()) holes.push_back(ON_Brep::Cast(o.geometry.get()));
    CHECK(holes.size() == 6);
    const auto r = dn::booleanSets({disk.get()}, holes, dn::BooleanOp::Difference, kTol);
    CHECK(r.error.empty() && r.breps.size() == 1 && r.breps[0]->IsSolid());
    if (r.breps.size() == 1) {
        const double expect = ON_PI * 400 * 5 - 6 * ON_PI * 4 * 5;
        CHECK(std::abs(dn::meshVolume(*r.breps[0]) - expect) < 0.01 * expect);
    }
}

TEST(array_10_rejects_cancel_undo)
{
    Session s;
    s.addSelected(ON_LineCurve(P(0, 0), P(1, 0)));
    s.type({"ArrayLinear", "0"});
    CHECK(s.run.active() && s.said.find("whole number") != std::string::npos);
    s.type({"1"});
    CHECK(s.run.active());  // 1 is too few for a linear array
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    s.type({"Array", "1", "1", "1"});
    CHECK(!s.run.active() && s.doc.objects().size() == 1);  // nothing to copy
    s.type({"ArrayLinear", "4", "0,0", "2,0"});
    CHECK(s.doc.objects().size() == 4);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Array", "3", "3", "1", "0"});
    CHECK(s.run.active() && s.said.find("must not be zero") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(array_11_file)
{
    Session s;
    s.addSelected(*box(0, 0, 0, 2, 2, 2));
    s.type({"Array", "2", "2", "1", "5", "5", ""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_array.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    bool solids = back.objects().size() == 4;
    for (const auto& o : back.objects()) {
        const auto* b = ON_Brep::Cast(o.geometry.get());
        solids = solids && b && b->IsValid() && b->IsSolid();
    }
    CHECK(solids);
    std::filesystem::remove(path);
}

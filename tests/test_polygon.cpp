// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Polygon (docs/commands/polygon.md).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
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
    // The last polygon's corners (without the closing repeat).
    std::vector<ON_3dPoint> corners() const
    {
        std::vector<ON_3dPoint> v;
        const auto* pl = doc.objects().empty() ? nullptr : ON_PolylineCurve::Cast(doc.objects().back().geometry.get());
        if (pl && pl->IsClosed())
            for (int i = 0; i + 1 < pl->m_pline.Count(); ++i) v.push_back(pl->m_pline[i]);
        return v;
    }
};
bool allAt(const std::vector<ON_3dPoint>& v, const ON_3dPoint& c, double r)
{
    for (const auto& p : v)
        if (std::abs(p.DistanceTo(c) - r) > 1e-9) return false;
    return !v.empty();
}
bool has(const std::vector<ON_3dPoint>& v, const ON_3dPoint& q)
{
    for (const auto& p : v)
        if (p.DistanceTo(q) < 1e-9) return true;
    return false;
}
}  // namespace

TEST(polygon_1_center_corner)
{
    Session s;
    s.type({"Polygon", "NumSides", "6", "0,0", "5,0"});
    const auto v = s.corners();
    CHECK(!s.run.active() && v.size() == 6 && allAt(v, P(0, 0), 5) && has(v, P(5, 0)));
    // Equal sides.
    bool equal = v.size() == 6;
    for (size_t i = 0; equal && i < v.size(); ++i) equal = std::abs(v[i].DistanceTo(v[(i + 1) % v.size()]) - 5) < 1e-9;
    CHECK(equal);
}

TEST(polygon_2_circumscribed)
{
    Session s;
    s.type({"Polygon", "NumSides", "6", "Circumscribed", "0,0", "4,0"});
    const auto v = s.corners();
    bool mids = v.size() == 6;
    for (size_t i = 0; mids && i < v.size(); ++i) mids = std::abs((0.5 * (v[i] + v[(i + 1) % v.size()])).DistanceTo(P(0, 0)) - 4) < 1e-9;
    CHECK(mids && has(v, P(4, 4 * std::tan(ON_PI / 6))));  // the edge round (4,0) is upright
    s.type({"Polygon", "NumSides", "5"});  // leave five for later
    s.run.input(dn::Input::escape());
}

TEST(polygon_3_edge)
{
    Session s;
    s.type({"Polygon", "Edge", "0,0", "4,0"});
    const auto v = s.corners();
    bool aboveAndEqual = v.size() == 5 && has(v, P(0, 0)) && has(v, P(4, 0));
    for (size_t i = 0; aboveAndEqual && i < v.size(); ++i)
        aboveAndEqual = v[i].y > -1e-9 && std::abs(v[i].DistanceTo(v[(i + 1) % v.size()]) - 4) < 1e-9;
    CHECK(aboveAndEqual);
}

TEST(polygon_4_star)
{
    Session s;
    s.type({"Polygon", "Star", "0,0", "0,5", "2"});
    const auto v = s.corners();
    bool alternate = v.size() == 10;
    for (size_t i = 0; alternate && i < v.size(); ++i) alternate = std::abs(v[i].DistanceTo(P(0, 0)) - (i % 2 ? 2 : 5)) < 1e-9;
    CHECK(alternate && has(v, P(0, 5)));
}

TEST(polygon_5_squares)
{
    Session s;
    s.run.start("Polygon", "Square from center and corner");
    s.type({"0,0", "3,3"});
    auto v = s.corners();
    CHECK(v.size() == 4 && has(v, P(3, 3)) && has(v, P(-3, -3)));
    s.run.start("Polygon", "Square from center and edge");
    s.type({"0,0", "3,0"});
    v = s.corners();
    CHECK(v.size() == 4 && has(v, P(3, 3)) && has(v, P(-3, -3)));
    s.run.start("Polygon", "Square from edge");
    s.type({"0,0", "2,0"});
    v = s.corners();
    CHECK(v.size() == 4 && has(v, P(2, 2)) && has(v, P(0, 2)));
    // The squares do not change the remembered number of sides.
    s.type({"Polygon", "0,0", "1,0"});
    CHECK(s.corners().size() == 5);
}

TEST(polygon_6_remembered_sides_and_typed_radius)
{
    Session s;
    s.type({"Polygon", "NumSides", "8", "0,0", "1,0"});
    s.type({"Polygon", "0,0", "3", "0,10"});  // radius 3, a corner towards +y
    const auto v = s.corners();
    CHECK(v.size() == 8 && allAt(v, P(0, 0), 3) && has(v, P(0, 3)));
    s.type({"Polygon", "NumSides", "5"});
    s.run.input(dn::Input::escape());
}

TEST(polygon_7_other_plane)
{
    Session s;
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));  // Front
    s.type({"Polygon", "0,0", "5,0"});
    const auto v = s.corners();
    bool inPlane = v.size() == 5;
    for (const auto& p : v) inPlane = inPlane && std::abs(p.y) < 1e-9;
    CHECK(inPlane);
}

TEST(polygon_8_zero_escape_undo)
{
    Session s;
    s.type({"Polygon", "0,0", "0"});
    CHECK(s.run.active() && s.said.find("greater than zero") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().empty());
    s.type({"Polygon", "0,0", "5,0"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(polygon_9_10_solid_and_file)
{
    Session s;
    s.type({"Polygon", "NumSides", "6", "0,0", "5,0"});
    const auto id = s.doc.objects().back().id;
    std::string why;
    auto solid = dn::extrudeCurve(*ON_Curve::Cast(s.doc.find(id)->geometry.get()), ON_3dVector(0, 0, 4), true, 0.001, why);
    CHECK(solid && solid->IsSolid() && std::abs(dn::meshVolume(*solid) - 1.5 * std::sqrt(3.0) * 25 * 4) < 1e-6);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_polygon.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* pl = back.objects().empty() ? nullptr : ON_PolylineCurve::Cast(back.objects()[0].geometry.get());
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 7);
    std::filesystem::remove(path);
    s.type({"Polygon", "NumSides", "5"});
    s.run.input(dn::Input::escape());
}

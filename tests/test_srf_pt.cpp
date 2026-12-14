// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SrfPt (docs/commands/srf_pt.md).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/commands/SrfPtCommand.h"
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
    const ON_Brep* brep() const
    {
        const ON_Brep* b = nullptr;
        for (const auto& o : doc.objects())
            if (const auto* x = ON_Brep::Cast(o.geometry.get())) b = x;
        return b;
    }
};
double area(const ON_Brep& b) { return dn::meshBrep(b).area(); }  // flat faces: the mesh area is exact
bool hasCorner(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (b.m_V[i].point.DistanceTo(p) < 1e-9) return true;
    return false;
}
}  // namespace

TEST(srfpt_1_square)
{
    Session s;
    s.type({"SrfPt", "0,0", "10,0", "10,10", "0,10"});
    const ON_Brep* b = s.brep();
    CHECK(!s.run.active() && b && b->IsValid() && std::abs(area(*b) - 100) < 1e-6);
    if (b) CHECK(hasCorner(*b, P(0, 0)) && hasCorner(*b, P(10, 0)) && hasCorner(*b, P(10, 10)) && hasCorner(*b, P(0, 10)));
}

TEST(srfpt_2_twisted)
{
    Session s;
    s.type({"SrfPt", "0,0,0", "10,0,0", "10,10,5", "0,10,0"});
    const ON_Brep* b = s.brep();
    CHECK(b && b->IsValid() && !b->m_F[0].SurfaceOf()->IsPlanar() && hasCorner(*b, P(10, 10, 5)));
    bool straight = b != nullptr;
    for (int i = 0; b && i < b->m_E.Count(); ++i) straight = straight && b->m_E[i].IsLinear();
    CHECK(straight);
}

TEST(srfpt_3_triangle)
{
    Session s;
    s.type({"SrfPt", "0,0", "10,0", "0,10", ""});
    const ON_Brep* b = s.brep();
    CHECK(!s.run.active() && b && b->IsValid() && std::abs(area(*b) - 50) < 1e-6);
}

TEST(srfpt_4_5_rejects)
{
    Session s;
    s.type({"SrfPt", "0,0", "0,0"});
    CHECK(s.run.active() && s.said.find("repeats a corner") != std::string::npos);
    s.type({"10,0", "20,0"});
    CHECK(s.run.active() && s.said.find("on one line") != std::string::npos);
    s.type({"10,10", "0,10"});
    CHECK(!s.run.active() && s.brep());
}

TEST(srfpt_6_joins_with_a_neighbour)
{
    Session s;
    s.type({"SrfPt", "0,0", "10,0", "10,10", "0,10"});
    s.type({"SrfPt", "10,0", "20,0", "20,10,3", "10,10"});
    s.type({"SelAll", "Join"});
    int breps = 0;
    for (const auto& o : s.doc.objects()) breps += ON_Brep::Cast(o.geometry.get()) != nullptr;
    CHECK(breps == 1 && s.brep()->m_F.Count() == 2);
}

TEST(srfpt_7_cancel_undo)
{
    Session s;
    s.type({"SrfPt", "0,0", "10,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.brep());
    s.type({"SrfPt", "0,0", "10,0", "10,10", "0,10", "Undo"});
    CHECK(!s.brep());
}

TEST(srfpt_8_file)
{
    Session s;
    s.type({"SrfPt", "0,0,0", "10,0,0", "10,10,5", "0,10,0"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_srfpt.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* b = ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(b && b->IsValid() && hasCorner(*b, P(10, 10, 5)));
    std::filesystem::remove(path);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Plane (docs/commands/plane.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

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
    void pick(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    const ON_Brep* brep() const { return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get()); }
};
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool flatSheet(const ON_Brep* b)
{
    return b && b->IsValid() && b->m_F.Count() == 1 && b->m_E.Count() == 4 && b->m_T.Count() == 4 && !b->IsSolid();
}
ON_3dVector faceNormal(const ON_Brep& b)
{
    const ON_BrepFace& f = b.m_F[0];
    ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
    return f.m_bRev ? -n : n;
}
bool hasCorner(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (b.m_V[i].point.DistanceTo(p) < 1e-9) return true;
    return false;
}
}  // namespace

TEST(plane_1_corner_to_corner)
{
    Session s;
    s.type({"Plane"});
    CHECK(s.run.prompt().text == "First corner of plane");
    s.type({"0,0", "10,20"});
    const ON_Brep* b = s.brep();
    CHECK(!s.run.active() && flatSheet(b));
    CHECK(near(dn::brepArea(*b).value, 200, 1e-6));
    CHECK(faceNormal(*b).z > 0.99);
    CHECK(hasCorner(*b, P(0, 0)) && hasCorner(*b, P(10, 0)) && hasCorner(*b, P(10, 20)) && hasCorner(*b, P(0, 20)));
    CHECK(s.doc.selected().size() == 1);
    // Dragged the other way round: still faces up.
    s.type({"Plane", "0,0", "-10,20"});
    CHECK(flatSheet(s.brep()) && faceNormal(*s.brep()).z > 0.99);
    s.type({"Plane", "0,0", "-10,-20"});
    CHECK(flatSheet(s.brep()) && faceNormal(*s.brep()).z > 0.99);
    s.type({"Plane", "0,0", "10,-20"});
    CHECK(flatSheet(s.brep()) && faceNormal(*s.brep()).z > 0.99);
}

TEST(plane_2_typed_sizes)
{
    Session s;
    s.type({"Plane", "5,5", "8", "3"});
    const ON_Brep* b = s.brep();
    CHECK(!s.run.active() && flatSheet(b) && near(dn::brepArea(*b).value, 24, 1e-6));
    CHECK(hasCorner(*b, P(13, 8)));
    s.type({"Plane", "5,5"});
    (void)s.run.preview(P(0, 0));  // the cursor is to the lower left
    s.type({"8", "3"});
    CHECK(flatSheet(s.brep()) && hasCorner(*s.brep(), P(-3, 2)) && faceNormal(*s.brep()).z > 0.99);
}

TEST(plane_3_center)
{
    Session s;
    s.type({"Plane", "Center", "10,10", "14,13"});
    const ON_Brep* b = s.brep();
    CHECK(flatSheet(b) && near(dn::brepArea(*b).value, 48, 1e-6));
    CHECK(hasCorner(*b, P(6, 7)) && hasCorner(*b, P(14, 13)));
}

TEST(plane_4_three_points)
{
    Session s;
    s.type({"Plane", "3Point", "0,0", "3,4", "-4,3"});
    const ON_Brep* b = s.brep();
    CHECK(flatSheet(b) && near(dn::brepArea(*b).value, 25, 1e-6));
    CHECK(hasCorner(*b, P(3, 4)) && hasCorner(*b, P(-4, 3)) && hasCorner(*b, P(-1, 7)));
}

TEST(plane_5_6_vertical_and_buttons)
{
    Session s;
    s.type({"Plane", "Vertical", "0,0,0", "10,0,0", "6"});
    const ON_Brep* b = s.brep();
    CHECK(flatSheet(b) && near(dn::brepArea(*b).value, 60, 1e-6));
    CHECK(hasCorner(*b, P(10, 0, 6)) && hasCorner(*b, P(0, 0, 6)));
    // The toolbar buttons start the command with the way of drawing set.
    Session t;
    CHECK(t.run.start("Plane", "Vertical"));
    CHECK(t.run.promptLine().find("Vertical") == std::string::npos);
    t.run.input(dn::Input::escape());
    CHECK(t.run.start("Plane", "3Point"));
    CHECK(t.run.promptLine().find("3Point") == std::string::npos);
    t.type({"0,0", "10,0", "0,5"});
    CHECK(flatSheet(t.brep()) && near(dn::brepArea(*t.brep()).value, 50, 1e-6));
}

TEST(plane_7_refusals_escape_undo)
{
    Session s;
    s.type({"Plane", "0,0", "0,0"});
    CHECK(s.run.active() && s.doc.objects().empty());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
    s.type({"Plane", "0,0", "10,20"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(plane_8_used_afterwards)
{
    Session s;
    s.type({"Plane", "0,0", "10,20"});
    const auto plane = s.doc.objects().back().id;
    // Meshes as two triangles.
    int lost = 0;
    const ON_Mesh m = dn::closedMesh(*s.brep(), dn::meshQuality(*s.brep(), 1), &lost);
    CHECK(m.FaceCount() == 2 && !lost);
    // Extrudes to a closed solid.
    s.doc.setSelection({plane});
    s.type({"ExtrudeSrf", "5"});
    CHECK(s.brep() && s.brep()->IsSolid() && near(dn::brepVolume(*s.brep()).value, 1000, 1e-6));
    // Cuts a box in two.
    Session c;
    c.type({"Box", "0,0", "10,10", "10"});
    const auto box = c.doc.objects().back().id;
    c.type({"Plane", "Vertical", "5,-5,-5", "5,15,-5", "20"});
    const auto cutter = c.doc.objects().back().id;
    c.doc.setSelection({box});
    c.type({"Split"});
    c.doc.setSelection({cutter});
    c.type({""});
    int breps = 0;
    for (const auto& o : c.doc.objects())
        if (o.id != cutter && ON_Brep::Cast(o.geometry.get())) ++breps;
    CHECK(breps == 2);
}

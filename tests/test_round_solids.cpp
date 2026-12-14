// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cone, TruncatedCone, Tube, Torus (docs/commands/cone_tube_torus.md, section 5).
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;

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
    const ON_Brep* brep() const { return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool solid(const ON_Brep* b, int faces) { return b && b->IsValid() && b->IsSolid() && b->m_F.Count() == faces; }

// Faces point out: the volume from the mesh, with its own signs, is positive.
bool normalsOut(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.01;
    s.maxAngle = 10;
    const ON_Mesh m = dn::closedMesh(b, s);
    const ON_3dPoint o = b.BoundingBox().Center();
    double v = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        auto tri = [&](int p, int q, int r) {
            v += ON_CrossProduct(ON_3dPoint(m.Vertex(p)) - o, ON_3dPoint(m.Vertex(q)) - o) * (ON_3dPoint(m.Vertex(r)) - o);
        };
        tri(f.vi[0], f.vi[1], f.vi[2]);
        if (f.IsQuad()) tri(f.vi[0], f.vi[2], f.vi[3]);
    }
    return v > 0;
}
bool meshesClosed(const ON_Brep& b)
{
    for (int q = 0; q < 3; ++q) {
        int lost = 0;
        const ON_Mesh m = dn::closedMesh(b, dn::meshQuality(b, q), &lost);
        if (m.FaceCount() == 0 || lost || !m.IsClosed() || !m.IsManifold() || !m.IsOriented()) return false;
    }
    return true;
}
}  // namespace

TEST(round_1_cone)
{
    Session s;
    s.type({"Cone", "0,0,0", "5", "12"});
    CHECK(!s.run.active() && solid(s.brep(), 2));
    CHECK(near(dn::brepVolume(*s.brep()).value, 100 * kPi));
    CHECK(near(dn::brepArea(*s.brep()).value, 90 * kPi));
    CHECK(normalsOut(*s.brep()));
    CHECK(near(s.brep()->BoundingBox().m_max.z, 12) && s.doc.selected().size() == 1);
    s.type({"Cone", "20,0,0", "5", "-12"});  // downward
    CHECK(solid(s.brep(), 2) && near(s.brep()->BoundingBox().m_min.z, -12) && normalsOut(*s.brep()));
    CHECK(near(dn::brepVolume(*s.brep()).value, 100 * kPi));
    s.type({"Cone", "40,0,0", "5"});
    s.run.input(dn::Input::picked(ON_3dPoint(40, 0, 7)));  // a picked height
    CHECK(near(s.brep()->BoundingBox().m_max.z, 7));
}

TEST(round_2_truncated_cone)
{
    Session s;
    s.type({"TruncatedCone", "0,0,0", "5", "4", "2"});
    CHECK(!s.run.active() && solid(s.brep(), 3));
    CHECK(near(dn::brepVolume(*s.brep()).value, kPi * 4 * (25 + 10 + 4) / 3));
    CHECK(near(dn::brepArea(*s.brep()).value, 25 * kPi + 4 * kPi + kPi * 7 * 5));
    CHECK(normalsOut(*s.brep()));
    s.type({"TruncatedCone", "20,0,0", "5", "4", "5"});  // the top as big as the base: a cylinder
    CHECK(solid(s.brep(), 3) && near(dn::brepVolume(*s.brep()).value, 100 * kPi));
    s.type({"TruncatedCone", "40,0,0", "3", "4", "Diameter", "16"});  // the top bigger than the base
    CHECK(solid(s.brep(), 3) && normalsOut(*s.brep()) && near(dn::brepVolume(*s.brep()).value, kPi * 4 * (9 + 24 + 64) / 3));
    s.type({"TruncatedCone", "60,0,0", "5", "BothSides", "4", "2"});
    CHECK(solid(s.brep(), 3) && near(s.brep()->BoundingBox().m_min.z, -4) && near(s.brep()->BoundingBox().m_max.z, 4));
    CHECK(near(dn::brepVolume(*s.brep()).value, kPi * 8 * (25 + 10 + 4) / 3));
}

TEST(round_3_tube)
{
    Session s;
    s.type({"Tube", "0,0,0", "3", "5", "10"});
    CHECK(!s.run.active() && solid(s.brep(), 4));
    const double a = s.brep() ? dn::brepVolume(*s.brep()).value : 0;
    CHECK(near(a, 160 * kPi) && normalsOut(*s.brep()));
    CHECK(near(dn::brepArea(*s.brep()).value, 2 * 16 * kPi + 2 * kPi * (3 + 5) * 10));
    s.type({"Tube", "20,0,0", "5", "3", "10"});
    CHECK(solid(s.brep(), 4) && near(dn::brepVolume(*s.brep()).value, a));
    CHECK(near(s.brep()->BoundingBox().m_max.x, 25));
    s.type({"Tube", "40,0,0", "5", "Diameter", "6", "BothSides", "-5"});
    CHECK(solid(s.brep(), 4) && near(dn::brepVolume(*s.brep()).value, a));
    CHECK(near(s.brep()->BoundingBox().Diagonal().z, 10) && near(s.brep()->BoundingBox().Center().z, 0));
}

TEST(round_4_torus)
{
    Session s;
    s.type({"Torus"});
    CHECK(s.run.prompt().text == "Center of torus");
    s.type({"0,0,0", "10", "2"});
    CHECK(!s.run.active() && solid(s.brep(), 1));
    CHECK(near(dn::brepVolume(*s.brep()).value, 80 * kPi * kPi, 1e-4));
    CHECK(near(dn::brepArea(*s.brep()).value, 80 * kPi * kPi, 1e-4));
    CHECK(normalsOut(*s.brep()));
    CHECK(near(s.brep()->BoundingBox().m_max.x, 12, 1e-3) && near(s.brep()->BoundingBox().m_max.z, 2, 1e-3));
    s.type({"Torus", "Vertical", "40,0,0", "10", "Diameter", "4"});
    CHECK(solid(s.brep(), 1) && near(dn::brepVolume(*s.brep()).value, 80 * kPi * kPi, 1e-4));
}

TEST(round_5_base_ways)
{
    Session s;
    s.type({"Cone", "2Point", "0,0", "10,0", "12"});
    CHECK(solid(s.brep(), 2) && near(dn::brepVolume(*s.brep()).value, 100 * kPi));
    s.type({"Cone", "Vertical", "30,0,0", "5", "12"});
    CHECK(solid(s.brep(), 2) && near(dn::brepVolume(*s.brep()).value, 100 * kPi));
    CHECK(!near(s.brep()->BoundingBox().Diagonal().z, 12));
    s.type({"Tube", "3Point", "50,0", "60,0", "55,5", "3", "10"});
    CHECK(solid(s.brep(), 4) && near(dn::brepVolume(*s.brep()).value, 160 * kPi));
}

TEST(round_6_refusals)
{
    Session s;
    s.type({"Cone", "0,0,0", "5", "0"});
    CHECK(s.run.active() && s.saidText("must not be zero") && s.doc.objects().empty());
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.type({"TruncatedCone", "0,0,0", "5", "4", "0"});
    CHECK(s.run.active() && s.saidText("use Cone") && s.doc.objects().empty());
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.type({"Tube", "0,0,0", "5", "5"});
    CHECK(s.run.active() && s.saidText("must differ"));
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.type({"Tube", "0,0,0", "5", "-2"});
    CHECK(s.run.active() && s.saidText("greater than zero"));
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.type({"Torus", "0,0,0", "5", "5"});
    CHECK(s.run.active() && s.saidText("smaller than the large"));
    s.type({"7"});
    CHECK(s.run.active() && s.doc.objects().empty());
    s.run.input(dn::Input::escape());
}

TEST(round_7_meshes_closed)
{
    Session s;
    s.type({"Cone", "0,0,0", "5", "12"});
    CHECK(meshesClosed(*s.brep()));
    s.type({"TruncatedCone", "20,0,0", "5", "4", "2"});
    CHECK(meshesClosed(*s.brep()));
    s.type({"Tube", "40,0,0", "3", "5", "10"});
    CHECK(meshesClosed(*s.brep()));
    s.type({"Torus", "70,0,0", "10", "2"});
    CHECK(meshesClosed(*s.brep()));
}

TEST(round_7_boolean)
{
    // How far the part above z = 0 is from `vol`; negative when the cut did not give a solid.
    auto cut = [](std::initializer_list<const char*> make, double vol) {
        Session s;
        s.type(make);
        const auto shape = s.last();
        s.type({"Box", "-50,-50,-50", "50,50", "50"});  // z from -50 to 0
        const auto half = s.last();
        s.doc.clearSelection();
        s.type({"BooleanDifference"});
        s.doc.setSelection({shape});
        s.type({""});
        s.doc.setSelection({half});
        s.type({""});
        if (s.doc.selected().empty()) return -1.0;
        const auto* b = ON_Brep::Cast(s.doc.find(s.doc.selected()[0])->geometry.get());
        return b && b->IsSolid() ? std::abs(dn::brepVolume(*b).value - vol) : -2.0;
    };
    const double a = cut({"Cone", "0,0,-6", "5", "12"}, kPi * 2.5 * 2.5 * 6 / 3);
    CHECK(a >= 0 && a < 0.02);
    const double b = cut({"Tube", "0,0,-5", "3", "5", "10"}, 80 * kPi);
    CHECK(b >= 0 && b < 0.02);
    const double c = cut({"Torus", "0,0,0", "10", "2"}, 40 * kPi * kPi);
    CHECK(c >= 0 && c < 0.05);
    const double d = cut({"TruncatedCone", "0,0,-4", "6", "8", "2"}, kPi * 4 * (16 + 8 + 4) / 3);
    CHECK(d >= 0 && d < 0.02);
}

TEST(round_7_fillet_the_round_edges)
{
    auto rounded = [](std::initializer_list<const char*> make) {
        Session s;
        s.type(make);
        const auto id = s.last();
        const ON_Brep* br = s.brep();
        int e = -1;
        for (int i = 0; i < br->m_E.Count() && e < 0; ++i)
            if (br->m_E[i].m_ti.Count() == 2 && br->m_E[i].IsClosed() && near(br->m_E[i].PointAtStart().z, br->m_E[i].PointAt(br->m_E[i].Domain().Mid()).z)) e = i;
        if (e < 0) return false;
        const double before = dn::brepVolume(*br).value;
        const int faces = br->m_F.Count();
        s.type({"FilletEdge", "Radius", "0.5"});
        s.run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
        s.type({"", ""});
        const auto* now = ON_Brep::Cast(s.doc.find(id)->geometry.get());
        return now && now->IsSolid() && now->m_F.Count() == faces + 1 && dn::brepVolume(*now).value < before;
    };
    CHECK(rounded({"Cone", "0,0,0", "5", "12"}));
    CHECK(rounded({"TruncatedCone", "0,0,0", "5", "4", "2"}));
    CHECK(rounded({"Tube", "0,0,0", "3", "5", "10"}));
}

TEST(round_8_undo_and_escape)
{
    Session s;
    s.type({"Torus", "0,0,0", "10", "2"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
    s.type({"Cone", "0,0,0", "5"});
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().empty() && !s.run.active());
}

TEST(round_8_previews)
{
    Session s;
    s.type({"Cone", "0,0,0", "5"});
    CHECK(s.run.prompt().constrainTo.has_value() && !s.run.preview(ON_3dPoint(0, 0, 8)).shapes.empty());
    s.run.input(dn::Input::escape());
    s.type({"TruncatedCone", "0,0,0", "5", "4"});
    CHECK(s.run.preview(ON_3dPoint(3, 0, 0)).readout.find("3.00") != std::string::npos);
    s.run.input(dn::Input::escape());
    s.type({"Tube", "0,0,0", "5"});
    CHECK(s.run.preview(ON_3dPoint(3, 0, 0)).shapes.size() == 2);
    s.run.input(dn::Input::escape());
    s.type({"Torus", "0,0,0", "10"});
    CHECK(s.run.preview(ON_3dPoint(2, 0, 0)).guides.size() == 1);
    s.run.input(dn::Input::escape());
}

// The largest angle between a vertex normal at the tip and the normals of the triangle's other corners.
static double turnAtTip(const ON_Mesh& m, double z, int& atTip)
{
    double worst = 0;
    atTip = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        for (int k = 0; k < 3; ++k) {
            if (std::abs(ON_3dPoint(m.Vertex(f.vi[k])).z - z) > 1e-9) continue;
            ++atTip;
            for (int o = 0; o < 3; ++o) {
                if (o == k) continue;
                ON_3dVector p(m.m_N[f.vi[k]]), q(m.m_N[f.vi[o]]);
                p.Unitize();
                q.Unitize();
                worst = std::max(worst, std::acos(std::clamp(p * q, -1.0, 1.0)) * 180 / kPi);
            }
        }
    }
    return worst;
}

TEST(round_9_cone_shades_smoothly)
{
    // The normals at the tip follow the ones just below it, all the way round: no long streaks down the side.
    Session s;
    s.type({"Cone", "0,0,0", "5", "12"});
    const auto id = s.last();
    int atTip = 0;
    for (const dn::MeshSettings& set : {dn::displaySettings(*s.brep()), dn::meshQuality(*s.brep(), 1)}) {
        const ON_Mesh m = dn::closedMesh(*s.brep(), set);
        CHECK(m.IsClosed() && m.HasVertexNormals());
        CHECK(turnAtTip(m, 12, atTip) < 12 && atTip > 8);
    }
    // The same after the base edge is rounded (the side face is then trimmed).
    int e = -1;
    for (int i = 0; i < s.brep()->m_E.Count() && e < 0; ++i)
        if (s.brep()->m_E[i].IsClosed() && s.brep()->m_E[i].m_ti.Count() == 2) e = i;
    s.type({"FilletEdge", "Radius", "0.5"});
    s.run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
    s.type({"", ""});
    const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
    CHECK(b && b->m_F.Count() == 3);
    const ON_Mesh m = dn::closedMesh(*b, dn::displaySettings(*b));
    CHECK(m.IsClosed());
    CHECK(turnAtTip(m, 12, atTip) < 12 && atTip > 8);
}

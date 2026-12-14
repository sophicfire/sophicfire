// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19: Audit, Audit3dmFile, Bounce, EMap, Hydrostatics, DimCreaseAngle, Dot0-Dot9
// (docs/commands/analysis_annotation.md, section 5; Percentage is in test_osnap_oneshot.cpp).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>

#include "core/Audit.h"
#include "core/Bounce.h"
#include "core/CommandRunner.h"
#include "core/CreaseAngle.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Hydrostatics.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
};
std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::string tempFile(const char* name)
{
    return (std::filesystem::temp_directory_path() / (std::string("dnurbs_test_") + name + "_" + std::to_string(getpid()) + ".3dm")).string();
}
}  // namespace

TEST(audit_1_clean_document)
{
    dn::initOpenNurbs();
    Session s;
    s.doc.add(*box(P(0, 0, 0), P(10, 10, 10)));
    s.doc.add(ON_LineCurve(P(0, 0), P(5, 5)));
    const dn::AuditReport r = dn::auditDocument(s.doc);
    CHECK(r.problems == 0 && r.warnings == 0);
    CHECK(has(r.summary, "Audit: no problems found in 2 objects"));
    s.run.typed("Audit");
    CHECK(!s.run.active() && has(s.said, "no problems found"));
}

TEST(audit_2_broken_references)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(5, 5)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 1), P(5, 6)));
    CHECK(b != 0);
    // An object on a layer that does not exist, with the first one's ID (as a damaged file could bring).
    dn::Object bad = *s.doc.find(a);
    bad.id = 9000;
    bad.layer = 42;
    s.doc.restore(bad);
    // A block that contains itself.
    dn::BlockDefinition def;
    def.id = ON_CreateId();
    def.name = "Loop";
    dn::BlockMember m;
    ON_InstanceRef ref;
    ref.m_instance_definition_uuid = def.id;
    ref.m_xform = ON_Xform::IdentityTransformation;
    m.object.geometry = std::make_shared<ON_InstanceRef>(ref);
    def.members.push_back(m);
    s.doc.setBlocks({def});
    const dn::AuditReport r = dn::auditDocument(s.doc);
    const std::string t = r.text();
    CHECK(r.problems >= 3);
    CHECK(has(t, "its layer (42) does not exist"));
    CHECK(has(t, "has the same ID as object 1"));
    CHECK(has(t, "block \"Loop\": contains itself"));
    CHECK(has(r.summary, "problem"));
}

TEST(audit3dm_3_4_file)
{
    Session s;
    s.doc.add(*box(P(0, 0, 0), P(10, 10, 10)));
    s.doc.add(ON_LineCurve(P(0, 0), P(5, 5)));
    const std::string path = tempFile("audit3dm");
    CHECK(dn::write3dm(s.doc, path));
    const dn::AuditReport r = dn::audit3dmFile(path);
    const std::string t = r.text();
    CHECK(r.problems == 0);
    CHECK(has(r.summary, "reads cleanly"));
    CHECK(has(t, "Objects: 2"));
    CHECK(has(t, "3dm version: "));
    // Cut in half: it no longer reads cleanly.
    const auto size = std::filesystem::file_size(path);
    std::filesystem::resize_file(path, size / 2);
    const dn::AuditReport cut = dn::audit3dmFile(path);
    CHECK(cut.problems > 0 && has(cut.summary, "has problems"));
    std::filesystem::remove(path);
    const dn::AuditReport none = dn::audit3dmFile(path);
    CHECK(none.problems == 1 && has(none.summary, "cannot open"));
}

TEST(bounce_5_between_plates)
{
    dn::BounceTargets t;
    t.add(*box(P(-100, -100, -1), P(100, 100, 0)));   // its top at z = 0
    t.add(*box(P(-100, -100, 10), P(100, 100, 11)));  // its bottom at z = 10
    const dn::BounceResult r = dn::bounce(t, P(0, 0, 5), ON_3dVector(1, 0, -1), 3, 50);
    CHECK(r.hits == 3 && r.path.size() == 5);
    if (r.path.size() == 5) {
        CHECK(r.path[1].DistanceTo(P(5, 0, 0)) < 1e-9);
        CHECK(r.path[2].DistanceTo(P(15, 0, 10)) < 1e-9);
        CHECK(r.path[3].DistanceTo(P(25, 0, 0)) < 1e-9);
        // Going up again at 45 degrees, 50 long.
        const ON_3dVector last = r.path[4] - r.path[3];
        CHECK(near(last.Length(), 50, 1e-9) && near(last.x, last.z, 1e-9) && last.z > 0);
    }
    CHECK(near(r.length, 5 * std::sqrt(2.0) + 2 * 10 * std::sqrt(2.0), 1e-9));
    // Through the command: one polyline of five points.
    Session s;
    const auto a = s.doc.add(*box(P(-100, -100, -1), P(100, 100, 0)));
    const auto b = s.doc.add(*box(P(-100, -100, 10), P(100, 100, 11)));
    s.doc.setSelection({a, b});
    s.run.typed("Bounce");
    s.run.typed("MaxBounces=3");
    s.run.input(dn::Input::picked(P(0, 0, 5)));
    s.run.input(dn::Input::picked(P(1, 0, 4)));
    CHECK(!s.run.active() && s.doc.objects().size() == 3 && has(s.said, "3 hits"));
    const auto* pl = ON_PolylineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(pl && pl->PointCount() == 5);
}

TEST(bounce_6_sphere_exact)
{
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 10)));
    dn::BounceTargets t;
    t.add(*ball);
    const dn::BounceResult r = dn::bounce(t, P(-30, 3, 0), ON_3dVector(1, 0, 0), 5, 20);
    CHECK(r.hits == 1 && r.path.size() == 3);
    if (r.path.size() == 3) {
        const ON_3dPoint h = r.path[1];
        CHECK(near(h.DistanceTo(P(0, 0, 0)), 10, 1e-6));
        CHECK(near(h.x, -std::sqrt(91.0), 1e-6) && near(h.y, 3, 1e-6));
        ON_3dVector n = h - P(0, 0, 0);
        n.Unitize();
        const ON_3dVector d(1, 0, 0);
        ON_3dVector want = d - 2 * (d * n) * n;
        ON_3dVector got = r.path[2] - h;
        got.Unitize();
        CHECK((got - want).Length() < 1e-6);
    }
}

TEST(hydrostatics_7_box)
{
    std::unique_ptr<ON_Brep> b = box(P(0, 0, 0), P(10, 20, 5));
    const ON_Mesh m = dn::closedMesh(*b, dn::meshQuality(*b, 2));
    const dn::HydrostaticsResult r = dn::hydrostatics({m}, 2);
    CHECK(r.ok);
    CHECK(near(r.volume, 400, 1e-9));
    CHECK(r.buoyancy.DistanceTo(P(5, 10, 1)) < 1e-9);
    CHECK(near(r.waterplaneArea, 200, 1e-9));
    CHECK(r.flotation.DistanceTo(P(5, 10, 2)) < 1e-9);
    CHECK(near(r.length, 10, 1e-9) && near(r.beam, 20, 1e-9) && near(r.draft, 2, 1e-9));
    CHECK(near(r.wettedArea, 200 + 2 * (10 * 2 + 20 * 2), 1e-9));
    CHECK(near(r.cb, 1, 1e-9) && near(r.cw, 1, 1e-9) && near(r.cm, 1, 1e-9) && near(r.cp, 1, 1e-9));
    CHECK(near(r.midshipArea, 40, 1e-9));
    CHECK(near(r.inertiaTransverse, 10.0 * 8000 / 12, 1e-6) && near(r.inertiaLongitudinal, 20.0 * 1000 / 12, 1e-6));
    CHECK(near(r.kb, 1, 1e-9) && near(r.bmTransverse, 10.0 * 8000 / 12 / 400, 1e-9));
    // The mesh turned inside out gives the same.
    ON_Mesh flipped = m;
    flipped.Flip();
    CHECK(near(dn::hydrostatics({flipped}, 2).volume, 400, 1e-9));
    // Above and under the water.
    CHECK(!dn::hydrostatics({m}, -1).ok && has(dn::hydrostatics({m}, -1).why, "above"));
    CHECK(!dn::hydrostatics({m}, 6).ok && has(dn::hydrostatics({m}, 6).why, "under water"));
    // Through the command.
    Session s;
    const auto id = s.doc.add(*b);
    s.doc.setSelection({id});
    s.run.typed("Hydrostatics");
    s.run.typed("2");
    CHECK(!s.run.active() && has(s.said, "Volume displacement: 400"));
}

TEST(hydrostatics_8_sphere)
{
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 10)));
    const ON_Mesh m = dn::closedMesh(*ball, dn::meshQuality(*ball, 2));
    const dn::HydrostaticsResult r = dn::hydrostatics({m}, 0);
    CHECK(r.ok);
    const double half = 2.0 / 3.0 * ON_PI * 1000;
    CHECK(std::abs(r.volume - half) < 0.005 * half);
    CHECK(std::abs(r.waterplaneArea - ON_PI * 100) < 0.005 * ON_PI * 100);
    CHECK(near(r.buoyancy.z, -3.75, 0.05));  // 3r/8 below the centre
    CHECK(near(r.buoyancy.x, 0, 1e-6) && near(r.buoyancy.y, 0, 1e-6));
}

TEST(dim_crease_angle_9_box_edge)
{
    std::unique_ptr<ON_Brep> b = box(P(0, 0, 0), P(10, 10, 10));
    int edge = -1;
    for (int e = 0; e < b->m_E.Count(); ++e) {
        const ON_3dPoint s = b->m_E[e].PointAtStart(), t = b->m_E[e].PointAtEnd();
        if (std::abs(s.y) < 1e-9 && std::abs(s.z) < 1e-9 && std::abs(t.y) < 1e-9 && std::abs(t.z) < 1e-9) edge = e;
    }
    CHECK(edge >= 0);
    std::string why;
    const auto c = dn::creaseAt(*b, edge, P(5, 0, 0), why);
    CHECK(c && near(c->angle, 90, 1e-6));
    if (c) {
        CHECK(c->at.DistanceTo(P(5, 0, 0)) < 1e-9);
        // Into the faces: +Y and +Z.
        CHECK((std::abs(c->dir1.y - 1) < 1e-9 && std::abs(c->dir2.z - 1) < 1e-9) ||
              (std::abs(c->dir1.z - 1) < 1e-9 && std::abs(c->dir2.y - 1) < 1e-9));
    }
    Session s;
    const auto id = s.doc.add(*b);
    s.run.typed("DimCreaseAngle");
    s.run.input(dn::Input::pickedEdge(id, edge, P(5, 0, 0)));
    s.run.input(dn::Input::picked(P(5, 3, 3)));
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
    const auto* d = ON_DimAngular::Cast(s.doc.objects().back().geometry.get());
    CHECK(d && near(d->Measurement(), ON_PI / 2, 1e-9));
    // The arc outside: the outer angle, 270.
    std::unique_ptr<ON_DimAngular> outer = dn::creaseDimension(*c, P(5, -3, -3));
    CHECK(outer && near(outer->Measurement(), 1.5 * ON_PI, 1e-9));
    // An open edge: one face only.
    std::unique_ptr<ON_Brep> face(b->DuplicateFace(0, false));
    CHECK(!dn::creaseAt(*face, 0, face->m_E[0].PointAtStart(), why) && has(why, "only one face"));
}

TEST(dot_numbers_10)
{
    Session s;
    s.run.typed("Dot3");
    s.run.input(dn::Input::picked(P(0, 0)));
    s.run.input(dn::Input::picked(P(1, 0)));
    s.run.input(dn::Input::picked(P(2, 0)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    for (const dn::Object& o : s.doc.objects()) {
        const auto* d = ON_TextDot::Cast(o.geometry.get());
        CHECK(d && ON_String(d->PrimaryText()) == "3");
    }
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().empty());
    for (int n = 0; n <= 9; ++n) CHECK(dn::createCommand("Dot" + std::to_string(n)) != nullptr);
}

TEST(emap_12_with_zebra)
{
    Session s;
    const auto a = s.doc.add(*box(P(0, 0, 0), P(10, 10, 10)));
    const auto b = s.doc.add(*box(P(20, 0, 0), P(30, 10, 10)));
    s.doc.setSelection({a});
    s.run.typed("EMap");
    CHECK(s.doc.emap(a) && s.doc.zebra(a) && !s.doc.emap(b));
    s.doc.setZebra(b, true);
    s.run.typed("ZebraOff");
    CHECK(s.doc.emap(a) && !s.doc.zebra(b));
    s.doc.clearSelection();
    s.run.typed("EMap");
    s.run.typed("Style=Horizon");
    s.doc.setSelection({b});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.emapStyle() == 1 && s.doc.emap(b));
    // Zebra on an EMap object: stripes instead.
    s.doc.setZebra(b, true);
    CHECK(!s.doc.emap(b) && s.doc.zebra(b));
    // Curvature colours turn it off too.
    s.doc.setCurvatureAnalysis(a, true);
    CHECK(!s.doc.emap(a));
    s.doc.setEMap(a, true);
    CHECK(s.doc.emap(a) && !s.doc.curvatureAnalysis(a));
    s.run.typed("EMapOff");
    CHECK(!s.doc.anyEMap() && s.doc.zebra(b));
}

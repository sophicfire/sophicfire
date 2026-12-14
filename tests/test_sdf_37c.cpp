// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37C (docs/commands/batch37_plan.md, docs/commands/sdf.md): the SDF tree as GLSL for the viewport's ray marcher,
// SDF to NURBS with its deviation from the field, and what get_object and check say about SDF objects. The picture
// itself (ray-marched against a NURBS box, depth and coverage) is checked in dnurbs_viewport_tests.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/Sdf.h"
#include "core/SdfGlsl.h"
#include "core/SdfNurbs.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

dn::SdfNode partOf(dn::SdfShape s, ON_3dVector size, ON_3dVector at = ON_3dVector(0, 0, 0))
{
    dn::SdfNode n;
    n.shape = s;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    return n;
}

dn::SdfTree sphereTree(double r)
{
    dn::SdfTree t;
    t.root.children.push_back(partOf(dn::SdfShape::Sphere, ON_3dVector(r, r, r)));
    return t;
}

// A 20 box with a sphere of radius 8 blended onto its top (blend 3).
dn::SdfTree boxBall()
{
    dn::SdfTree t;
    t.root.children.push_back(partOf(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
    dn::SdfNode b = partOf(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dVector(0, 0, 10));
    b.blend = 3;
    t.root.children.push_back(b);
    return t;
}

int count(const std::string& s, const std::string& what)
{
    int n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
}

const dn::Info* field(const dn::Info& i, const char* key) { return i.get(key); }

}  // namespace

TEST(sdf_37c_glsl_code_and_numbers)
{
    dn::SdfTree t = boxBall();
    const auto g = dn::sdfGlsl(t);
    CHECK(g.has_value());
    if (!g) return;
    // A function per node (the root and two parts) and the map.
    CHECK(count(g->code, "(vec3 pp) {") == 3);
    CHECK(g->code.find("float sdfMap(vec3 p)") != std::string::npos);
    CHECK(g->code.find("sdfSminR(d, dk, kk)") != std::string::npos);  // the ball's round union
    CHECK(g->params.size() % 4 == 0 && g->params.size() / 4 == 15);   // 5 slots a node
    CHECK(g->stepScale == 1.0 && g->fields.empty());
    // The ball's slots: its inverse place (z -10) and its blend (slot 3 of its five).
    CHECK(std::abs(g->params[(5 + 2) * 4 + 3] - -10.f) < 1e-6);
    CHECK(std::abs(g->params[(5 + 3) * 4 + 1] - 3.f) < 1e-6);
    // A new blend is only numbers: the same code.
    t.root.children[1].blend = 5;
    const auto g2 = dn::sdfGlsl(t);
    CHECK(g2 && g2->code == g->code && g2->params != g->params);
    // A new operation or style is new code.
    t.root.children[1].op = dn::SdfOp::Subtract;
    t.root.children[1].blendStyle = dn::SdfBlendStyle::Chamfer;
    const auto g3 = dn::sdfGlsl(t);
    CHECK(g3 && g3->code != g->code && g3->code.find("sdfSmaxC(d, -dk, kk)") != std::string::npos);
    // Modifiers: a twist slows the march down (the distance is no longer exact), a repeat along y is code.
    t.root.mods.push_back({dn::SdfModKind::Twist, 20, 1, 2, 0});
    dn::SdfModifier rep;
    rep.kind = dn::SdfModKind::Repeat, rep.a = 30, rep.count = 3, rep.axis = 1;
    t.root.children[0].mods.push_back(rep);
    const auto g4 = dn::sdfGlsl(t);
    CHECK(g4 && g4->stepScale < 0.5 && g4->code.find("q.y -= m.x * k") != std::string::npos);
    // Every shape and modifier writes code.
    dn::SdfTree all;
    for (auto s : {dn::SdfShape::Sphere, dn::SdfShape::Box, dn::SdfShape::Cylinder, dn::SdfShape::Capsule, dn::SdfShape::Cone,
                   dn::SdfShape::Torus})
        all.root.children.push_back(partOf(s, ON_3dVector(2, 1, 3)));
    dn::SdfNode ex = partOf(dn::SdfShape::Extrude, ON_3dVector(1, 1, 2));
    ex.loops = {{ON_2dPoint(0, 0), ON_2dPoint(4, 0), ON_2dPoint(4, 3), ON_2dPoint(0, 3)}, {ON_2dPoint(1, 1), ON_2dPoint(2, 1), ON_2dPoint(2, 2)}};
    all.root.children.push_back(ex);
    dn::SdfNode rv = partOf(dn::SdfShape::Revolve, ON_3dVector(1, 1, 1));
    rv.loops = {{ON_2dPoint(0, 0), ON_2dPoint(2, 0), ON_2dPoint(1, 3), ON_2dPoint(0, 3)}};
    all.root.children.push_back(rv);
    for (auto m : {dn::SdfModKind::Round, dn::SdfModKind::Shell, dn::SdfModKind::Bend, dn::SdfModKind::Taper, dn::SdfModKind::RadialRepeat,
                   dn::SdfModKind::Mirror, dn::SdfModKind::Noise})
        all.root.mods.push_back({m, 0.2, 1, 4, 2});
    const auto ga = dn::sdfGlsl(all);
    CHECK(ga && ga->outlinePoints == 11);
    CHECK(ga && ga->code.find("sdfLoops(q.xy") != std::string::npos && ga->code.find("sdfLoops(vec2(length(q.xy), q.z)") != std::string::npos);
    CHECK(ga && ga->code.find("sdfNoise(q / bb)") != std::string::npos && ga->code.find("sdfCone(") != std::string::npos);
    // A sampled field is a 3D texture; five are more than it binds.
    auto grid = std::make_shared<dn::ScalarGrid>();
    grid->nx = grid->ny = grid->nz = 4;
    grid->v.assign(64, 1.f);
    dn::SdfTree fields;
    for (int i = 0; i < 5; ++i) {
        dn::SdfNode f = partOf(dn::SdfShape::Field, ON_3dVector(1, 1, 1));
        f.field = grid;
        fields.root.children.push_back(f);
    }
    std::string why;
    CHECK(!dn::sdfGlsl(fields, &why) && why.find("sampled") != std::string::npos);
    fields.root.children.resize(2);
    const auto gf = dn::sdfGlsl(fields);
    // Card SDF-DISP: sampled parts are read through sdfFieldValue (trilinear, cubic for normals, a safe outside).
    CHECK(gf && gf->fields.size() == 2 && gf->code.find("sdfFieldValue(sdfField1") != std::string::npos);
    // Nothing visible: nothing to draw.
    dn::SdfTree hidden = sphereTree(1);
    hidden.root.children[0].hidden = true;
    CHECK(!dn::sdfGlsl(hidden));
}

TEST(sdf_37c_gpu_cache_follows_the_object)
{
    const dn::SdfTree t = boxBall();
    const ON_Xform at = ON_Xform::TranslationTransformation(100, 0, 0);
    auto g = std::make_shared<const ON_Mesh>(dn::sdfObjectMesh(t, at));
    const auto a = dn::cachedSdfGpu(g);
    CHECK(a && a == dn::cachedSdfGpu(g));
    CHECK(a && std::abs(a->toWorld.m_xform[0][3] - 100) < 1e-9);
    CHECK(a && a->box.m_min.z < -10 && a->box.m_max.z > 18);  // round the box and the ball, grown a little
    CHECK(dn::sdfDisplayOf(*g) == "gpu ray-marched");
    // A plain mesh has none.
    auto plain = std::make_shared<const ON_Mesh>(dn::sdfMesh(t));
    CHECK(!dn::cachedSdfGpu(plain) && dn::sdfDisplayOf(*plain).empty());
    dn::sdfGpuDisplay() = false;
    CHECK(dn::sdfDisplayOf(*g).find("mesh") == 0);
    dn::sdfGpuDisplay() = true;
}

TEST(sdf_37c_to_nurbs_sphere_and_box)
{
    // A sphere of radius 10: a closed polysurface close to it.
    {
        dn::SdfObject o{sphereTree(10), ON_Xform::IdentityTransformation};
        dn::SdfNurbsSettings s;
        s.quads = 200;
        const auto t0 = std::chrono::steady_clock::now();
        const dn::SdfNurbsResult r = dn::sdfToNurbs(o, s, 0.001);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.brep != nullptr);
        if (!r.brep) {
            std::printf("    sphere: %s\n", r.why.c_str());
            return;
        }
        const double exact = 4.0 / 3.0 * ON_PI * 1000;
        std::printf("    sphere r10: %d faces, %s; fit miss %.2g; %.2f s\n", r.faces, r.text().c_str(), r.fitMiss, secs);
        CHECK(r.brep->IsSolid() && r.brep->IsValid());
        CHECK(r.faces >= 100 && r.faces <= 400);
        CHECK(r.deviation.samples > 1000 && r.deviation.max < 0.1 && r.deviation.mean < 0.02);
        CHECK(std::abs(r.volume - exact) / exact < 0.005 && std::abs(r.sdfVolume - exact) / exact < 0.01);
    }
    // The box with the ball blended on, placed at 50,0,0 and scaled 2: the model's units.
    {
        dn::SdfObject o{boxBall(), ON_Xform::TranslationTransformation(50, 0, 0) * ON_Xform::DiagonalTransformation(2)};
        dn::SdfNurbsSettings s;
        s.quads = 500;
        const dn::SdfNurbsResult r = dn::sdfToNurbs(o, s, 0.001);
        CHECK(r.brep != nullptr);
        if (!r.brep) {
            std::printf("    box and ball: %s\n", r.why.c_str());
            return;
        }
        std::printf("    box + ball (x2): %d faces, %s\n    ways: %s\n", r.faces, r.text().c_str(), r.log.c_str());
        ON_BoundingBox b;
        r.brep->GetTightBoundingBox(b);
        CHECK(r.brep->IsSolid());
        CHECK(std::abs(b.m_min.x - 30) < 1.0 && std::abs(b.m_max.x - 70) < 1.0 && std::abs(b.m_min.z + 20) < 1.0);
        // The deviation is in the model's units (the box is 40 across): the box's corners next to the blend are the worst (5 %), the mean far less.
        CHECK(r.deviation.max < 2.0 && r.deviation.mean < 0.2);
        CHECK(std::abs(r.volume - r.sdfVolume) / r.sdfVolume < 0.02);
    }
}

TEST(sdf_37c_commands_check_and_get_object)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.start("SDFNew", "Shape=Sphere Op=Union Blend=0");
    run.typed("0,0,0");
    run.typed("10");
    CHECK(doc.objects().size() == 1);
    const dn::ObjectId sdf = doc.objects().front().id;
    // get_object: how it is drawn and how far its mesh lies from the field.
    {
        const dn::Info info = dn::objectDetails(doc, *doc.find(sdf));
        const dn::Info* f = field(info, "sdf_field");
        CHECK(f != nullptr);
        if (f) {
            CHECK(f->get("display") && f->get("display")->text == "gpu ray-marched");
            CHECK(f->get("parts") && f->get("parts")->number == 1);
            CHECK(f->get("mesh_deviation") && f->get("mesh_deviation")->number < 0.05);
            std::printf("    get_object sdf_field: mesh deviation %.4f\n", f->get("mesh_deviation") ? f->get("mesh_deviation")->number : -1);
        }
    }
    // SDFToNURBS: one polysurface, one undo step, the deviation in its message.
    const size_t steps = doc.undoNames().size();
    doc.setSelection({sdf});
    run.start("SDFToNURBS", "Keep=None Quads=150");
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 2);
    CHECK(doc.undoNames().size() == steps + 1);
    CHECK(said.find("deviation from the SDF max") != std::string::npos);
    std::printf("    SDFToNURBS: %s\n", said.c_str());
    const dn::ObjectId nurbs = doc.objects().back().id;
    const auto* b = ON_Brep::Cast(doc.find(nurbs)->geometry.get());
    CHECK(b && b->IsSolid());
    // check deviation measures with the field: small for the NURBS copy, 0.5 for a sphere of 10.5.
    dn::CheckRequest q;
    q.ids = {nurbs};
    q.against = {sdf};
    q.checks = {"deviation"};
    {
        const dn::Info r = dn::runChecks(doc, q);
        const dn::Info* res = r.get("results");
        const dn::Info* max = res && !res->list.empty() ? res->list[0].get("max") : nullptr;
        CHECK(max && max->number < 0.1);
    }
    std::unique_ptr<ON_Brep> big(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 10.5)));
    const dn::ObjectId ball = doc.add(*big);
    q.ids = {ball};
    {
        const dn::Info r = dn::runChecks(doc, q);
        const dn::Info* res = r.get("results");
        const dn::Info* max = res && !res->list.empty() ? res->list[0].get("max") : nullptr;
        CHECK(max && std::abs(max->number - 0.5) < 0.06);
    }
    // SDFToMesh Output=NURBS is the same; undo takes it away.
    doc.setSelection({sdf});
    run.start("SDFToMesh", "Output=NURBS Keep=None Quads=100");
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 4 && ON_Brep::Cast(doc.objects().back().geometry.get()));
    CHECK(doc.undo());
    CHECK(doc.objects().size() == 3);
}

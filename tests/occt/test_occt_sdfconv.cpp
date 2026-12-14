// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-CONV (docs/commands/sdf.md, "SDF-CONV 完成"): SDFToNURBS on blended SDF objects gives NURBS from the parts' own
// surfaces with the blends filled by fillets fitted to them (OCCT's variable fillet, as the app has it), never a mesh.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SolidKernel.h"
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#include "testing.h"

namespace {

struct SessionSC {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    SessionSC()
    {
        static const bool installed = [] {
            dn::occt::installEdgeRounding();
            dn::occt::installFaceOffsetting();
            dn::occt::installDirectEdit();
            dn::occt::installFaceOps();
            dn::occt::installFeatureRemoval();
            return true;
        }();
        (void)installed;
        dn::setSolidKernel(dn::SolidKernel::Auto);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
};

// The user's scene (2026-12-08): a five-sided truncated pyramid and a torus through its front edge, sampled (64 cells)
// and joined with a blend.
dn::ObjectId userSceneSC(SessionSC& s, double blend)
{
    s.type({"Polygon", "NumSides", "5"});
    s.run.input(dn::Input::escape());
    s.type({"TruncatedPyramid", "-88.6474,71.0933,0", "-88.6474,-31.9554,0", "-88.6474,-31.9554,254.211", "-96.0939,20.3389,0"});
    const dn::ObjectId pyr = s.last();
    s.type({"Torus", "-88.6474,-31.9554,118.46", "114", "32.3"});
    const dn::ObjectId tor = s.last();
    s.doc.setSelection({pyr, tor});
    s.run.start("SDFFromObjects", "Cells=64");
    s.run.input(dn::Input::enter());
    const dn::ObjectId sdf = s.last();
    const dn::Object* o = s.doc.find(sdf);
    auto so = o && o->geometry ? dn::sdfOf(*o->geometry) : std::nullopt;
    if (!so || so->tree.root.children.size() != 2) return 0;
    so->tree.root.children[1].blend = blend;
    s.doc.replace(sdf, dn::sdfObjectMesh(so->tree, so->toWorld));
    return sdf;
}

dn::SdfNode partSC(dn::SdfShape sh, ON_3dVector size, ON_3dVector at)
{
    dn::SdfNode n;
    n.shape = sh;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    n.name = dn::sdfShapeName(sh);
    return n;
}

}  // namespace

// Box + sphere and box + cylinder, blended: the exact faces stay planes / the sphere / the cylinder, the band is fitted.
TEST(occt_sdfconv_1_primitives_blended)
{
    SessionSC session;
    for (int which = 0; which < 2; ++which) {
        dn::SdfTree t;
        t.root.children.push_back(partSC(dn::SdfShape::Box, ON_3dVector(40, 40, 40), ON_3dVector(0, 0, 20)));
        dn::SdfNode b = which == 0 ? partSC(dn::SdfShape::Sphere, ON_3dVector(14, 14, 14), ON_3dVector(0, 0, 44))
                                   : partSC(dn::SdfShape::Cylinder, ON_3dVector(9, 9, 40), ON_3dVector(5, 0, 50));
        b.blend = 4;
        t.root.children.push_back(b);
        const auto t0 = std::chrono::steady_clock::now();
        const dn::SdfExactBrepResult r = dn::sdfExactBrep(t, 0.001);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  %s: %s (%.2f s)\n", which == 0 ? "box + sphere" : "box + cylinder", r.brep ? r.text().c_str() : r.why.c_str(), secs);
        CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid());
        CHECK(r.seams > 0 && r.fittedFaces > 0 && r.exactFaces >= 6);
        CHECK(r.deviation < 0.12 * 4);       // within an eighth of the blend
        CHECK(r.exactDeviation < 0.05 * 4);  // the exact faces are the parts' own
        CHECK(r.exactArea > 4 * r.fittedArea);
    }
}

// The user's scene: SDFToNURBS and SDFToMesh Output=NURBS give a closed polysurface of the pyramid's planes, the torus and
// fitted fillets; Output=Mesh a mesh; Output=SubD a SubD.
TEST(occt_sdfconv_2_user_scene_outputs)
{
    SessionSC s;
    const dn::ObjectId sdf = userSceneSC(s, 15);
    CHECK(sdf != 0);
    if (!sdf) return;
    struct Case {
        const char* command;
        const char* options;
        int kind;  // 0 mesh, 1 SubD, 2 brep
    };
    for (const Case& c : {Case{"SDFToNURBS", "", 2}, Case{"SDFToMesh", "Output=NURBS", 2}, Case{"SDFToMesh", "Output=Mesh", 0},
                          Case{"SDFToMesh", "Output=SubD", 1}}) {
        s.doc.setSelection({sdf});
        s.said.clear();
        const auto t0 = std::chrono::steady_clock::now();
        s.run.start(c.command, c.options);
        s.run.input(dn::Input::enter());
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const ON_Geometry* g = s.doc.objects().back().geometry.get();
        std::printf("  %s %s (%.2f s): %s", c.command, c.options, secs, s.said.c_str());
        if (c.kind == 2) {
            const ON_Brep* b = ON_Brep::Cast(g);
            CHECK(b && b->IsValid() && b->IsSolid());
            CHECK(s.said.find("own surfaces with the blends filled") != std::string::npos);
            int planes = 0;
            for (int f = 0; b && f < b->m_F.Count(); ++f) planes += b->m_F[f].IsPlanar(nullptr, 1e-6);
            CHECK(planes >= 7);  // the pyramid's faces stay planes
        } else if (c.kind == 1) {
            CHECK(ON_SubD::Cast(g) != nullptr);
        } else {
            CHECK(ON_Mesh::Cast(g) != nullptr && !dn::isSdf(*g));
        }
    }
    // The fitted band's deviation from the SDF: within a quarter of the blend (a rolling ball is not the smooth minimum's
    // section; where the torus meets the faces almost tangentially the band is wide).
    const auto so = dn::sdfOf(*s.doc.find(sdf)->geometry);
    const dn::SdfExactBrepResult r = dn::sdfExactBrep(so->tree, 0.001);
    std::printf("  user scene: %s\n", r.brep ? r.text().c_str() : r.why.c_str());
    CHECK(r.brep && r.variable && r.deviation < 0.25 * 15 && r.exactDeviation < 0.25 * 15);
    CHECK(r.exactArea > 5 * r.fittedArea);
}

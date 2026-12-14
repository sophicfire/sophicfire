// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-CONV (docs/commands/sdf.md, "SDF-CONV 完成"): SDF objects converted to NURBS that are really NURBS (the parts'
// own surfaces, the blends filled with fitted surfaces) and to a clean SubD (straight creases, proper corners, an even
// strip along the blend, the right genus).
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/QuadRemesh.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SdfSubD.h"
#include "testing.h"

namespace {

struct SessionC {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    SessionC()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
};

// The user's scene (2026-12-08): a five-sided truncated pyramid and a torus through its front edge, made SDF parts
// (64 cells) and joined with a blend.
dn::ObjectId userScene(SessionC& s, double blend)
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

}  // namespace

TEST(sdfconv_0_probe)
{
    if (!std::getenv("DN_SDFCONV_PROBE")) return;
    for (const char* out : {"Output=SubD", "Output=NURBS"}) {
        SessionC s;
        const dn::ObjectId sdf = userScene(s, 15);
        CHECK(sdf != 0);
        if (!sdf) return;
        s.doc.setSelection({sdf});
        s.said.clear();
        auto t0 = std::chrono::steady_clock::now();
        s.run.start("SDFToMesh", out);
        s.run.input(dn::Input::enter());
        std::printf("  %s: %.2f s %s\n", out, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), s.said.c_str());
    }
}

namespace {

dn::SdfNode partC(dn::SdfShape sh, ON_3dVector size, ON_3dVector at)
{
    dn::SdfNode n;
    n.shape = sh;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    n.name = dn::sdfShapeName(sh);
    return n;
}

// A box of 40 with a ball (0) or an upright cylinder (1) blended on.
dn::SdfTree primitivesC(int which, double blend)
{
    dn::SdfTree t;
    t.root.children.push_back(partC(dn::SdfShape::Box, ON_3dVector(40, 40, 40), ON_3dVector(0, 0, 20)));
    dn::SdfNode b = which == 0 ? partC(dn::SdfShape::Sphere, ON_3dVector(14, 14, 14), ON_3dVector(0, 0, 44))
                               : partC(dn::SdfShape::Cylinder, ON_3dVector(9, 9, 40), ON_3dVector(5, 0, 50));
    b.blend = blend;
    t.root.children.push_back(b);
    t.resolution = 96;
    return t;
}

// The SubD of a tree as SDFToMesh Output=SubD makes it, with its numbers checked.
dn::SdfSubDResult checkSubD(const char* name, const dn::SdfTree& t, int quads)
{
    const auto t0 = std::chrono::steady_clock::now();
    dn::SdfExactSettings es;
    const dn::SdfExactResult ex = dn::sdfExactMesh(t, es);
    CHECK(ex.ok());
    if (!ex.ok()) return {};
    dn::SdfSubDSettings ss;
    ss.quads = quads;
    dn::SdfSubDResult r = dn::sdfSubD(ex.mesh, ex.faceSource, ss);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  %s: %s (with the exact mesh %.2f s)\n", name, r.subd ? r.text().c_str() : r.why.c_str(), secs);
    CHECK(r.subd != nullptr);
    if (!r.subd) return {};
    const double size = ex.mesh.BoundingBox().Diagonal().Length();
    CHECK(r.genus == r.surfaceGenus);                   // no tunnel made, none lost
    CHECK(r.cornersPlaced == r.trueCorners);           // every corner of the sharp edges has its point, tagged
    CHECK(r.corners >= r.trueCorners);
    CHECK(r.creaseOff < 1e-3 * size);                  // the creases run on the true edges (straight where they are)
    CHECK(r.deviation < 2e-3 * size);                  // the limit surface on the SDF's
    CHECK(r.surfaceDeviation < 1.2e-2 * size);         // between the limit points too: no dents or folds at the corners
    CHECK(r.thinFaces <= std::max(4, r.faces / 25));  // no fans of thin faces
    if (std::getenv("DN_SDFCONV_NO_CLEAN") || std::getenv("DN_SDFBAND_OLD")) return dn::SdfSubDResult(std::move(r));
    // Card SDF-BAND: no specks of sharp line (every corner a real one), no folds, fewer thin quads and extraordinary points
    // in sharp places than SDF-CONV left (user scene 46 -> 24 and 25 -> 19; box + cylinder 8 -> 3), the band's quads even.
    CHECK(r.bandFaces > 0 && r.bandSpread < 0.4);
    CHECK(r.thinFaces <= std::max(4, r.faces / 70));
    CHECK(r.extraordinarySharp <= std::max(10, r.faces / 95));
    CHECK(r.looseEnds == 0 || r.looseDeviation < 6e-3 * size);
    return dn::SdfSubDResult(std::move(r));
}

}  // namespace

// The SubD of the user's scene and of a box with a ball, a box with a cylinder (each blended): creases on the true sharp
// edges, a point at every corner, the right genus, few thin quads.
TEST(sdfconv_1_subd_clean)
{
    checkSubD("box + sphere", primitivesC(0, 4), 1200);
    checkSubD("box + cylinder", primitivesC(1, 4), 1200);
    SessionC s;
    const dn::ObjectId sdf = userScene(s, 15);
    CHECK(sdf != 0);
    if (!sdf) return;
    const auto so = dn::sdfOf(*s.doc.find(sdf)->geometry);
    checkSubD("the user's pyramid + torus", so->tree, 2000);
}

// Every Output gives what it says, SDFToNURBS a polysurface (never the mesh it gave before: the user, 2026-12-08).
TEST(sdfconv_2_outputs)
{
    SessionC s;
    const dn::ObjectId sdf = s.doc.add(dn::sdfObjectMesh(primitivesC(0, 4), ON_Xform::IdentityTransformation));
    struct Case {
        const char* command;
        const char* options;
        int kind;  // 0 mesh, 1 SubD, 2 brep
    };
    for (const Case& c : {Case{"SDFToNURBS", "", 2}, Case{"SDFToMesh", "Output=NURBS", 2}, Case{"SDFToMesh", "Output=NURBS Keep=None Quads=150", 2},
                          Case{"SDFToMesh", "Output=Mesh", 0}, Case{"SDFToMesh", "Output=SubD Quads=600", 1}}) {
        s.doc.setSelection({sdf});
        s.said.clear();
        const size_t before = s.doc.objects().size();
        s.run.start(c.command, c.options);
        s.run.input(dn::Input::enter());
        std::printf("  %s %s: %s", c.command, c.options, s.said.c_str());
        CHECK(s.doc.objects().size() == before + 1);
        const ON_Geometry* g = s.doc.objects().back().geometry.get();
        if (c.kind == 2) {
            const ON_Brep* b = ON_Brep::Cast(g);
            CHECK(b && b->IsValid() && b->IsSolid());
            CHECK(s.said.find("gave the exact mesh") == std::string::npos);
        } else if (c.kind == 1) {
            CHECK(ON_SubD::Cast(g) != nullptr);
        } else {
            CHECK(ON_Mesh::Cast(g) != nullptr && !dn::isSdf(*g));
        }
    }
}

// Card SDF-BAND: the numbers before -> after on the three scenes. The old ways run only with DN_SDFBAND_TABLE=1 (they take
// as long again): DN_SDFCONV_NO_CLEAN (QuadRemesh as it comes), DN_SDFBAND_OLD (SDF-CONV's clean-up).
TEST(sdfconv_3_band_table)
{
    SessionC s;
    const dn::ObjectId sdf = userScene(s, 15);
    CHECK(sdf != 0);
    if (!sdf) return;
    const dn::SdfTree user = dn::sdfOf(*s.doc.find(sdf)->geometry)->tree;
    struct Scene {
        const char* name;
        dn::SdfTree tree;
        int quads;
    };
    const Scene scenes[] = {{"user", user, 2000}, {"box+sphere", primitivesC(0, 4), 1200}, {"box+cylinder", primitivesC(1, 4), 1200}};
    const bool table = std::getenv("DN_SDFBAND_TABLE") != nullptr;
    std::printf("  %-13s %-9s %7s %6s %6s %6s %6s %8s %7s %9s %7s %6s\n", "scene", "way", "spread", "rows", "thin", "EPsh", "loose", "looseDev",
                "crOff", "surfMax", "mean", "secs");
    for (const Scene& sc : scenes) {
        for (int way = table ? 0 : 2; way < 3; ++way) {
            if (way == 0) setenv("DN_SDFCONV_NO_CLEAN", "1", 1);
            if (way == 1) setenv("DN_SDFBAND_OLD", "1", 1);
            dn::SdfExactSettings es;
            const dn::SdfExactResult ex = dn::sdfExactMesh(sc.tree, es);
            dn::SdfSubDSettings ss;
            ss.quads = sc.quads;
            const dn::SdfSubDResult r = dn::sdfSubD(ex.mesh, ex.faceSource, ss);
            if (way == 0) unsetenv("DN_SDFCONV_NO_CLEAN");
            if (way == 1) unsetenv("DN_SDFBAND_OLD");
            CHECK(r.subd != nullptr);
            if (!r.subd) continue;
            static const char* ways[] = {"raw", "SDF-CONV", "SDF-BAND"};
            std::printf("  %-13s %-9s %7.2f %3d-%-2d %6d %6d %6d %8.2f %7.3f %9.2f %7.3f %6.2f\n", sc.name, ways[way], r.bandSpread, r.bandRowsMin,
                        r.bandRowsMax, r.thinFaces, r.extraordinarySharp, r.looseEnds, r.looseDeviation, r.creaseOff, r.surfaceDeviation,
                        r.meanSurfaceDeviation, r.remeshSeconds + (r.seconds - r.remeshSeconds));
        }
    }
}

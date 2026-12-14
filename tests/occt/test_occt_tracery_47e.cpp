// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47E (docs/commands/tracery.md section 16): the sweep way, which needs OCCT's general fuse (as the app has it):
// each section swept along several designs is one valid closed solid; a flat section's volume is the bar region's area
// times the height, so the bars meet at three-way junctions, cusps and touching circles without gaps or doubling; the
// solid's closed mesh agrees. Built only with OCCT.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/TraceryBars.h"
#include "core/TraceryMotifs.h"
#include "core/TracerySolid.h"
#include "occt/OcctConvert.h"
#include "occt/OcctStretch.h"
#include "testing.h"

using namespace dn::tracery;

namespace {

SolidSource designSource47e(const std::string& example)
{
    SolidSource src;
    auto s = motifExample(example);
    if (!s) return src;
    auto g = motifGraph(*s, "T");
    if (!g) return src;
    src.kind = "design";
    src.name = example;
    src.plane = g->plane;
    src.skeleton = skeletonOf(evaluate(*g));
    src.halfWidths.assign(src.skeleton.size(), s->bar / 2);
    src.layers = s->layers;
    return src;
}

double regionArea(const SolidSource& src)
{
    double a = 0;
    for (const RegionFace& f : sourceFaces(src)) {
        auto add = [&](const BarLoop& l, double sign) {
            std::unique_ptr<ON_Curve> c = loopCurve(Graph{}, l);
            dn::Measured m;
            if (dn::enclosedArea(*c, 1e-6, m)) a += sign * m.value;
        };
        add(f.outer, 1);
        for (const BarLoop& h : f.holes) add(h, -1);
    }
    return a;
}

struct Case {
    std::string design, section;
    bool exact;  // the fuse must make it NURBS (else the section-following mesh may)
};

}  // namespace

TEST(occt_tracery_47e_sweep_solids)
{
    dn::occt::installDirectEdit();
    const std::vector<Case> cases = {{"circles6", "flat", true}, {"circles6", "round", false}, {"star5", "flat", true},  {"star5", "round", true},
                                     {"star5", "bevel", true},   {"panel", "flat", true},      {"panel", "bevel", true}, {"rosette", "flat", true},
                                     {"rosette", "moulding:cornice", false}, {"window", "round", false}};
    for (const Case& c : cases) {
        const SolidSource src = designSource47e(c.design);
        const double flatArea = regionArea(src);
        SolidSpec s;
        s.method = "sweep";
        s.section = c.section;
        s.path = "centre";  // 47E's sweep along the centre lines (card 47G made the outline the default)
        s.height = 6;
        s.output = "mesh";
        if (!c.exact) s.resolution = 200;
        s.output = c.exact ? "nurbs" : "sdf";
        const auto t0 = std::chrono::steady_clock::now();
        const SolidResult r = growSolid(src, s, 1e-3);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    %s %s: %s%s (%.1f s)\n", c.design.c_str(), c.section.c_str(), r.why.c_str(), r.summary.c_str(), secs);
        CHECK(r.ok() && r.closed && r.pieces == 1);
        if (!r.ok()) continue;
        if (c.exact) {
            CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid() && r.exact);
            if (!r.brep) continue;
            ON_Mesh m = dn::closedMesh(*r.brep, dn::displaySettings(*r.brep));
            const double mv = std::fabs(dn::meshVolume(m));
            if (!(std::fabs(mv - r.volume) < 0.02 * r.volume)) std::printf("    mesh volume %g vs %g\n", mv, r.volume);
            CHECK(std::fabs(mv - r.volume) < 0.02 * r.volume);
        } else
            CHECK((r.brep && r.brep->IsSolid()) || (r.mesh && r.mesh->IsValid()));
        if (c.section == "flat") {
            const double rel = std::fabs(r.volume - flatArea * s.height) / (flatArea * s.height);
            if (!(rel < 0.01)) std::printf("    flat sweep: volume %g, area x height %g\n", r.volume, flatArea * s.height);
            CHECK(rel < 0.01);
        } else
            CHECK(r.volume < flatArea * s.height * 1.01 && r.volume > 0.3 * flatArea * s.height);
    }
}

// Card 47G: the sweep along the outlines (the default path) is one closed polysurface that OCCT's own checker finds
// valid and closed, OCCT's volume agrees with the sweep's own, and it is quick, with no fuse at all.
TEST(occt_tracery_47g_outline_valid)
{
    struct Case47g {
        std::string design, section;
        bool straightOuter;
    };
    const std::vector<Case47g> cases = {{"window", "round", false},  {"circles6", "round", false}, {"panel", "round", false},
                                        {"rosette", "moulding:cornice", false}, {"window", "bevel", true}, {"star5", "flat", false},
                                        {"circles6", "groove", false}, {"panel", "ridge", false}};
    for (const Case47g& c : cases) {
        const SolidSource src = designSource47e(c.design);
        SolidSpec s;
        s.method = "sweep";
        s.section = c.section;
        s.height = 6;
        s.output = "nurbs";
        s.stepOuter = !c.straightOuter;
        const SolidResult r = growSolid(src, s, 1e-3);
        std::printf("    %s %s: %s%s\n", c.design.c_str(), c.section.c_str(), r.why.c_str(), r.summary.c_str());
        CHECK(r.ok() && r.closed && r.pieces == 1 && r.exact && r.brep);
        if (!r.brep) continue;
        CHECK(r.summary.find("along the outlines") != std::string::npos);
        std::string why;
        const TopoDS_Shape sh = dn::occt::toShape(*r.brep, why);
        CHECK(!sh.IsNull());
        if (sh.IsNull()) {
            std::printf("    OCCT: %s\n", why.c_str());
            continue;
        }
        const bool valid = dn::occt::shapeValid(sh), closed = dn::occt::shapeClosedSolid(sh);
        const double ov = std::fabs(dn::occt::shapeVolume(sh));
        if (!valid || !closed || !(std::fabs(ov - r.volume) < 0.002 * r.volume))
            std::printf("    OCCT valid %d closed %d volume %g vs %g\n", valid, closed, ov, r.volume);
        CHECK(valid && closed);
        CHECK(std::fabs(ov - r.volume) < 0.002 * r.volume);
        CHECK(r.seconds < 5);
    }
}


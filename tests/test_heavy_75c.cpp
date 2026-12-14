// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75C (docs/commands/batch75_leftover_fixes.md, "75C 清单"): the heavy styles and masses, the slow generators.
// Each test first reproduced the slowness or the failure (it failed before the fix), then holds the fix.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "timing.h"
#include "core/BoundingBox.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/JewelryStyle.h"
#include "core/Meshing.h"
#include "core/Interrupt.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/StyleSheet.h"
#include "testing.h"

namespace {

double secondsSince(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

// Card 66S-2's lamp shade: a Product-scale hex lattice round an open cylinder (60 mm radius, 80 tall), the cells small
// enough for about 1200 openings.
std::shared_ptr<const ON_Geometry> lampShade(int* openings)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 60), 80);
    std::unique_ptr<ON_Brep> shade(ON_BrepCylinder(cyl, false, false));
    const dn::ObjectId t = doc.add(*shade);
    doc.setSelection({t});
    const size_t before = doc.objects().size();
    run.start("Lattice", "Scale=Product Pattern=Hex Cell=5.6");
    if (doc.objects().size() != before + 1) {
        std::printf("  Lattice on the shade: %s\n", said.c_str());
        return nullptr;
    }
    if (openings) {
        *openings = 0;
        if (const auto at = said.find(" openings"); at != std::string::npos) {
            const size_t b = said.rfind(' ', at - 1);
            *openings = std::atoi(said.c_str() + b + 1);
        }
    }
    return doc.objects().back().geometry;
}

}  // namespace

// L101: the first get_scene on 66S-2's lamp (about 1200 holes) took over 90 s working out its tight box (the trim
// checks in BoundingBox.cpp); the first display mesh about 17 s.
TEST(c75_lamp_tight_box_and_mesh_quick)
{
    int openings = 0;
    const auto g = lampShade(&openings);
    CHECK(g != nullptr);
    if (!g) return;
    std::printf("  lamp: %d openings\n", openings);
    CHECK(openings > 900);
    const auto* b = ON_Brep::Cast(g.get());
    CHECK(b != nullptr);
    if (!b) return;
    auto t0 = std::chrono::steady_clock::now();
    const ON_BoundingBox box = dn::tightBoxIn({g.get()}, ON_Plane::World_xy);
    const double boxSeconds = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    const dn::DisplayMesh m = dn::meshBrep(*b, dn::displaySettings(*g));
    const double meshSeconds = secondsSince(t0);
    std::printf("  lamp: tight box %.2f s, display mesh %.2f s (%d faces)\n", boxSeconds, meshSeconds, int(m.faces.size()));
    // The box: the shade's radius out to the sheet's outside, its height.
    CHECK(box.IsValid());
    CHECK(box.m_max.x > 60 && box.m_max.x < 62.5 && box.m_min.x < -60 && box.m_min.x > -62.5);
    CHECK(box.m_max.z > 79 && box.m_max.z < 80.5 && box.m_min.z > -0.5 && box.m_min.z < 1);
    CHECK(boxSeconds < testing::loadScaled(5));  // 75D: the limit stretches with the load
    CHECK(meshSeconds < testing::loadScaled(8));  // 75D: the limit stretches with the load
    CHECK(!m.faces.empty());
}

// ---------------------------------------------------------------- the styles on low masses

// L95, L97: parametric's 90° twist on the plot (40 x 40 m, 6 m high) left no building ("90° a storey is more than 45°").
// A style's twist is now eased to what the storeys carry, and said; a twist asked for by hand is still refused
// (test_mass_59a).
TEST(c75_parametric_plot_twist_eased)
{
    const auto t = dn::arch::previews::makeTile("parametric", "plot");
    if (!t.ok) std::printf("  parametric on the plot: %s\n", t.why.c_str());
    CHECK(t.ok);
    bool said = false;
    for (const auto& n : t.notes) said = said || n.find("twist eased") != std::string::npos;
    if (!said)
        for (const auto& n : t.notes) std::printf("  note: %s\n", n.c_str());
    CHECK(said);
}

// L95, L97: the early Zaha Hadid style on the tower went past 1.5 GB in a test instance (style_sheet: the building made
// at the model's own tolerance, 0.001 mm in a new millimetre model, then drawn with its materials).
TEST(c75_zaha_early_tower_lean)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);  // the tolerance left at a new model's 0.001
    const auto mass = dn::arch::previews::testMass("tower", 1000);
    CHECK(mass != nullptr);
    if (!mass) return;
    const double m0 = dn::processMemoryMB();
    auto t0 = std::chrono::steady_clock::now();
    dn::arch::style::SheetResult sr;
    std::string why;
    const bool ok = dn::arch::style::styleSheet({mass}, {"zaha-hadid-early"}, &doc, sr, why);
    if (!ok) std::printf("  not made: %s\n", why.c_str());
    CHECK(ok && !sr.steps.empty());
    if (!ok || sr.steps.empty()) return;
    const double made = secondsSince(t0), m1 = dn::processMemoryMB();
    t0 = std::chrono::steady_clock::now();
    dn::DiagramRequest rq;
    rq.steps = sr.steps;
    rq.style = &dn::arch::style::sheetDiagramStyle();
    rq.metersPerUnit = 0.001;
    rq.columns = 1;
    const dn::DiagramSheet sheet = dn::buildDiagram(rq);
    const double drawn = secondsSince(t0), m2 = dn::processMemoryMB();
    std::printf("  zaha-hadid-early on the tower at 0.001 mm: made %.1f s (%.0f MB more), drawn %.1f s (%.0f MB more)\n", made, m1 - m0, drawn, m2 - m1);
    CHECK(m2 - m0 < 800);
    CHECK(made + drawn < 45);
}

// ---------------------------------------------------------------- the slow jewelry builders

namespace {

// Builds a style on a piece, timed; prints it.
double timedBuild(const std::string& id, const std::string& piece, dn::jewelry::Piece& p)
{
    const auto t0 = std::chrono::steady_clock::now();
    std::string why;
    const bool ok = dn::jewelry::buildId(id, piece, p, why);
    const double s = secondsSince(t0);
    std::printf("  %s %s: %.1f s, %zu parts%s\n", id.c_str(), piece.c_str(), s, p.parts.size(), ok ? "" : (" (not made: " + why + ")").c_str());
    CHECK(ok);
    return s;
}

}  // namespace

// L108: a filigree set of four took 50-100 s (the floating-part search after the seats; 170 s under load before). The
// Victorian set is still slow: its time is the seat Booleans themselves (Boolean.cpp's sideOf meshes the host finely
// for every seat), left for the kernel's card (75B / batch 58).
TEST(c75_filigree_set_quick)
{
    double total = 0;
    for (const char* piece : {"ring", "pendant", "earrings", "bangle"}) {
        dn::jewelry::Piece p;
        total += timedBuild("filigree", piece, p);
    }
    std::printf("  the filigree set: %.1f s\n", total);
    CHECK(total < testing::loadScaled(40));  // 75D: the limit stretches with the load
}

// L109: a hand-made piece's floating parts searched (craft::joinFloating): the fine filigree earrings over 200 s.
TEST(c75_floating_search_quick)
{
    dn::jewelry::Piece p;
    const double s = timedBuild("cn-fine-filigree", "earrings", p);
    CHECK(s < testing::loadScaled(30));  // 75D: the limit stretches with the load
}

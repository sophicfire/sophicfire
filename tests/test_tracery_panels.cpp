// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Docs/commands/tracery.md section 18: the Tracery commands' right-hand panel, the ghost of the result while they run, and
// a design, a pattern and a solid opened again (a double click) and changed in place.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPanels.h"
#include "core/TraceryPattern.h"
#include "core/TracerySolid.h"
#include "testing.h"

using namespace dn::tracery;

namespace {

ON_BoundingBox boxOf(const dn::Preview& p)
{
    ON_BoundingBox b;
    for (const auto& m : p.meshes)
        for (const auto& v : m.mesh->vertices) b.Set(v, true);
    for (const auto& s : p.shapes)
        for (const auto& v : s) b.Set(v, true);
    return b;
}

// Each shown row's value is one its control can show.
int rowsThatRead(const dn::CommandRunner& run)
{
    const auto& p = run.prompt();
    if (!p.panel) return -1;
    int shown = 0;
    for (const auto& r : p.panel->rows)
        for (const auto& o : p.options)
            if (o.name == r.option) {
                ++shown;
                using Kind = dn::PanelSpec::Row::Kind;
                bool ok = true;
                if (r.kind == Kind::Slider) {
                    char* end = nullptr;
                    std::strtod(o.value.c_str(), &end);
                    ok = o.value == r.zero || (end && !*end && !o.value.empty());
                } else if (r.kind == Kind::Choice || (r.kind == Kind::Gallery && r.option != "Example"))
                    ok = std::find(r.choices.begin(), r.choices.end(), o.value) != r.choices.end();
                else if (r.kind == Kind::Toggle)
                    ok = o.value == "Yes" || o.value == "No";
                if (!ok) std::printf("  %s: %s=%s\n", p.panel->command.c_str(), r.option.c_str(), o.value.c_str());
                CHECK(ok);
                if (r.kind == Kind::Gallery) {
                    CHECK(r.pictures && r.pictures->size() == r.choices.size());
                    if (r.pictures)
                        for (const auto& pic : *r.pictures) CHECK(!pic.lines.empty());
                }
            }
    return shown;
}

}  // namespace

TEST(tracery_panel_1_every_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    for (const char* line : {"Tracery Example=Circles6", "Tracery Frame=Arch", "Tracery Frame=Rectangle Motif=Fill", "Arch", "Arch Type=ogee Depth=10", "Volute", "Moulding"}) {
        run.start(std::string(line).substr(0, std::string(line).find(' ')), std::string(line).find(' ') == std::string::npos ? "" : std::string(line).substr(std::string(line).find(' ') + 1));
        CHECK(run.active());
        CHECK(rowsThatRead(run) >= 4);
        const dn::Preview at0 = run.preview(ON_3dPoint::UnsetPoint), at = run.preview(ON_3dPoint(500, 0, 0));
        CHECK(!at0.shapes.empty());
        const ON_BoundingBox a = boxOf(at0), b = boxOf(at);
        CHECK(a.IsValid() && b.IsValid() && std::fabs(b.Center().x - a.Center().x - 500) < 1e-6);
        run.input(dn::Input::escape());
        CHECK(!run.active() && doc.objects().empty());
    }
}

TEST(tracery_panel_2_design_again)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("Tracery", "Example=Circles6 Size=100");
    run.typed("50,0,0");
    const std::string g = designNames(doc).empty() ? "" : designNames(doc).front();
    const auto bars = barsOf(doc, g);
    CHECK(bars != 0);
    const auto again = traceryAgainCommand(doc, bars);
    CHECK(again && again->first == "Tracery" && again->second == "Edit=" + g);
    if (!again) return;
    const double before = doc.find(bars)->geometry->BoundingBox().Diagonal().x;
    // given up: as it was, nothing hidden
    run.start(again->first, again->second);
    CHECK(run.active() && doc.find(bars)->hidden && !run.preview(ON_3dPoint::UnsetPoint).meshes.empty());
    run.typed("Size=150");
    CHECK(std::fabs(boxOf(run.preview(ON_3dPoint::UnsetPoint)).Center().x - 50) < 1e-6);
    run.input(dn::Input::escape());
    CHECK(!doc.find(bars)->hidden && std::fabs(doc.find(bars)->geometry->BoundingBox().Diagonal().x - before) < 1e-6);
    // a value, then another structure
    for (const char* change : {"Size=150", "Motif=Petals"}) {
        run.start(again->first, again->second);
        run.typed(change);
        run.input(dn::Input::enter());
        CHECK(!run.active());
        const auto now = barsOf(doc, g);
        const dn::Object* o = now ? doc.find(now) : nullptr;
        CHECK(o && !o->hidden);
        if (!o) return;
        const ON_BoundingBox b = o->geometry->BoundingBox();
        CHECK(b.Diagonal().x > before * 1.45 && b.Diagonal().x < before * 1.55 && std::fabs(b.Center().x - 50) < 0.5);
        for (const auto& [id, key] : productObjects(doc, g)) CHECK(!doc.find(id)->hidden);
    }
    CHECK(designNames(doc).size() == 1 && specOf(*loadGraph(doc, g))->motif == "petals");
    doc.undo();
    CHECK(specOf(*loadGraph(doc, g))->motif == "foils");
    doc.undo();
    CHECK(std::fabs(doc.find(barsOf(doc, g))->geometry->BoundingBox().Diagonal().x - before) < 1e-6);
    CHECK(!doc.find(barsOf(doc, g))->hidden);
}

TEST(tracery_panel_3_field_cut_solid)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("Tracery", "Example=Circles6 Size=100 BarWidth=6 Depth=0");
    run.typed("0,0,0");
    run.start("TraceryField", "Symmetry=Wallpaper Group=P4m CountX=2 CountY=2");
    CHECK(run.active() && rowsThatRead(run) >= 8);
    CHECK(!run.preview(ON_3dPoint::UnsetPoint).meshes.empty());
    run.typed("500,0,0");
    const std::string f = (patternNames(doc).empty() ? std::string() : patternNames(doc).back());
    const auto bars = patternBars(doc, f);
    CHECK(bars != 0);
    if (!bars) return;
    const auto again = traceryAgainCommand(doc, bars);
    CHECK(again && again->first == "TraceryField" && again->second == "Edit=" + f);
    const double wide = doc.find(bars)->geometry->BoundingBox().Diagonal().x;
    run.start("TraceryField", "Edit=" + f);
    run.typed("CountX=3");
    run.input(dn::Input::enter());
    const ON_BoundingBox b3 = doc.find(patternBars(doc, f))->geometry->BoundingBox();
    CHECK(std::fabs(b3.Diagonal().x - wide - 200) < 1 && loadPattern(doc, f)->field.nx == 3);

    // Cut: in the window a curve shows the cut first, Enter makes it.
    const ON_3dPoint mid = b3.Center();
    const auto circle = doc.add(ON_ArcCurve(ON_Circle(mid, 150)));
    doc.setSelection({circle});
    run.start("TraceryCut");
    CHECK(run.active() && rowsThatRead(run) >= 1);
    run.typed("Mode=Frame");
    const ON_BoundingBox shown = boxOf(run.preview(ON_3dPoint::UnsetPoint));
    CHECK(shown.IsValid() && std::fabs(shown.Diagonal().x - 300) < 12 && doc.find(patternBars(doc, f))->hidden);
    run.input(dn::Input::enter());
    CHECK(!run.active() && !doc.find(patternBars(doc, f))->hidden);
    CHECK(doc.find(patternBars(doc, f))->geometry->BoundingBox().Diagonal().x < 345);  // the control points' box: loose

    // Solid: each method shows; again in place.
    doc.setSelection({barsOf(doc, designNames(doc).front())});
    run.start("TracerySolid");
    for (const char* m : {"Method=Steps", "Method=SDF", "Method=Sweep", "Method=Steps", "Steps=3", "Steps=0", "Steps=2"}) {
        run.typed(m);
        CHECK(rowsThatRead(run) >= 3);
        CHECK(!run.preview(ON_3dPoint::UnsetPoint).meshes.empty());
    }
    run.input(dn::Input::enter());
    dn::ObjectId solid = 0;
    for (const auto& o : doc.objects())
        if (const auto a = traceryAgainCommand(doc, o.id); a && a->first == "TracerySolid") solid = o.id;
    CHECK(solid != 0);
    if (!solid) return;
    const auto so = traceryAgainCommand(doc, solid);
    run.start(so->first, so->second);
    CHECK(run.active());
    run.typed("Height=20");
    run.input(dn::Input::enter());
    int solids = 0;
    for (const auto& o : doc.objects())
        if (const auto a = traceryAgainCommand(doc, o.id); a && a->first == "TracerySolid") {
            ++solids;
            CHECK(!o.hidden && std::fabs(o.geometry->BoundingBox().Diagonal().z - 20) < 1e-6);
        }
    CHECK(solids == 1);
}

TEST(tracery_panel_4_map)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("Tracery", "Example=Circles6 BarWidth=1 Size=10 Depth=0");
    run.typed("0,0,0");
    run.start("TraceryField", "Symmetry=Wallpaper Group=P1 CountX=3 CountY=1");
    run.typed("100,0,0");
    const std::unique_ptr<ON_Brep> round(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_3dPoint(300, 0, 0), 40), 30), false, false));
    const auto cyl = doc.add(*round);
    doc.setSelection({cyl});
    run.start("TraceryMap");
    CHECK(run.active() && rowsThatRead(run) >= 2);
    run.typed("Mode=Ring");
    CHECK(boxOf(run.preview(ON_3dPoint::UnsetPoint)).Center().x > 250);
    {
        const ON_BoundingBox b = boxOf(run.preview(ON_3dPoint::UnsetPoint));  // on the cylinder
        CHECK(!run.preview(ON_3dPoint::UnsetPoint).meshes.empty());
        CHECK(std::fabs(b.m_min.x - 260) < 0.5 && std::fabs(b.m_max.x - 340) < 0.5 && b.m_min.z > -1 && b.m_max.z < 31);
    }
    run.typed("Periods=0");
    const size_t n = doc.objects().size();
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() > n);
    for (const auto& o : doc.objects()) CHECK(!o.hidden);
}

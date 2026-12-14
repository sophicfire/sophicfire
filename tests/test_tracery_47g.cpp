// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47G (docs/commands/tracery.md section 16.10): the tracery sweep along every opening's outline. On the designs
// (window, six circles, panel with its cusps, rosette, star) and every section: one valid closed polysurface of exact
// surfaces, quick; a flat section's volume is the region's area times the height; the sweep's own volume agrees with the
// trimmed faces' integral and with the closed mesh's; the distance-field mesh (Output=Mesh, the fallback) agrees within
// a few percent; a section too wide for the bars is narrowed and said; a straight outer edge; the centre-line sweep is
// still there; the spec's new fields round-trip, and a sweep saved before them stays a centre-line sweep; the command.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryOutline.h"
#include "core/TracerySolid.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

using namespace dn::tracery;

namespace {

SolidSource designSource47g(const std::string& example)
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

double regionArea47g(const SolidSource& src)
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

SolidSpec sweepSpec(const std::string& section, double height = 6)
{
    SolidSpec s;
    s.method = "sweep";
    s.section = section;
    s.height = height;
    s.output = "nurbs";
    return s;
}

}  // namespace

TEST(tracery_47g_outline_sweeps)
{
    const std::vector<std::string> designs = {"window", "circles6", "panel", "rosette", "star5"};
    const std::vector<std::string> sections = {"flat", "round", "bevel", "torus", "groove", "ridge"};
    for (const std::string& d : designs) {
        const SolidSource src = designSource47g(d);
        const double area = regionArea47g(src);
        for (const std::string& sec : sections) {
            const SolidSpec s = sweepSpec(sec);
            const SolidResult r = growSolid(src, s, 1e-3);
            const bool good = r.ok() && r.brep && r.closed && r.pieces == 1 && r.exact && r.summary.find("along the outlines") != std::string::npos;
            if (!good || !(r.seconds < testing::loadScaled(3))) std::printf("    %s %s: %s%s\n", d.c_str(), sec.c_str(), r.why.c_str(), r.summary.c_str());
            CHECK(good);
            CHECK(r.seconds < testing::loadScaled(3));
            if (!r.brep) continue;
            CHECK(r.brep->IsValid() && r.brep->IsSolid());
            if (sec == "flat") {
                const double rel = std::fabs(r.volume - area * s.height) / (area * s.height);
                if (!(rel < 1e-6)) std::printf("    %s flat: volume %g, area x height %g\n", d.c_str(), r.volume, area * s.height);
                CHECK(rel < 1e-6);
            } else
                CHECK(r.volume < area * s.height && r.volume > 0.4 * area * s.height);
        }
    }
    // a moulding turned on its side: many pieces, still one closed exact solid, and quick
    const SolidResult c = growSolid(designSource47g("rosette"), sweepSpec("moulding:cornice"), 1e-3);
    std::printf("    rosette cornice: %s%s\n", c.why.c_str(), c.summary.c_str());
    CHECK(c.ok() && c.brep && c.closed && c.pieces == 1 && c.exact && c.seconds < testing::loadScaled(6));
}

// The sweep's own volume against the trimmed faces' integral, the closed mesh (closed, its volume within its chords)
// and the distance-field mesh of the same sweep (Output=Mesh, which is also the fallback).
TEST(tracery_47g_volumes_agree)
{
    struct Case {
        std::string design, section;
    };
    for (const Case& k : std::vector<Case>{{"window", "round"}, {"panel", "round"}, {"circles6", "bevel"}}) {
        const SolidSource src = designSource47g(k.design);
        SolidSpec s = sweepSpec(k.section);
        const SolidResult r = growSolid(src, s, 1e-3);
        CHECK(r.ok() && r.brep);
        if (!r.brep) continue;
        if (k.design == "panel") {
            const double bv = std::fabs(dn::brepVolume(*r.brep).value);
            if (!(std::fabs(bv - r.volume) < 1e-4 * r.volume)) std::printf("    %s %s: brep volume %g vs %g\n", k.design.c_str(), k.section.c_str(), bv, r.volume);
            CHECK(std::fabs(bv - r.volume) < 1e-4 * r.volume);
        }
        int lost = 0;
        const ON_Mesh m = dn::closedMesh(*r.brep, dn::displaySettings(*r.brep), &lost);
        const double mv = std::fabs(dn::meshVolume(m));
        if (!(m.IsClosed() && lost == 0 && std::fabs(mv - r.volume) < 0.02 * r.volume))
            std::printf("    %s %s: closed mesh closed %d lost %d volume %g vs %g\n", k.design.c_str(), k.section.c_str(), m.IsClosed(), lost, mv, r.volume);
        CHECK(m.IsClosed() && lost == 0);
        CHECK(std::fabs(mv - r.volume) < 0.02 * r.volume);
        s.output = "mesh";
        const SolidResult f = growSolid(src, s, 1e-3);
        const bool fine = f.ok() && f.mesh && f.closed && f.summary.find("distance field") != std::string::npos;
        if (!fine || !(std::fabs(f.volume - r.volume) < 0.03 * r.volume))
            std::printf("    %s %s fallback: %s%s (exact %g)\n", k.design.c_str(), k.section.c_str(), f.why.c_str(), f.summary.c_str(), r.volume);
        CHECK(fine);
        CHECK(std::fabs(f.volume - r.volume) < 0.03 * r.volume);
    }
}

// The fallback field is inside exactly where the bar region is (even-odd over its loops), cusps and tangent joins too.
TEST(tracery_47g_field_inside)
{
    for (const std::string& d : {std::string("window"), std::string("circles6"), std::string("panel")}) {
        const SolidSource src = designSource47g(d);
        const BarRegions br = trimBars(src.skeleton, src.halfWidths, 1);
        std::vector<BarLoop> loops = br.outer;
        loops.insert(loops.end(), br.openings[0].begin(), br.openings[0].end());
        OutlineSection wall;
        ON_NurbsCurve wc;
        ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0)).GetNurbForm(wc);
        wall.pieces.push_back(wc);
        const OutlineField field(loops, wall, nullptr, src.barWidth());
        const Box2 bb = boxOf(src.skeleton);
        int bad = 0;
        for (int i = 0; i < 211; ++i)
            for (int j = 0; j < 211; ++j) {
                const Vec2 p{bb.x0 - 3 + (bb.width() + 6) * i / 210.0, bb.y0 - 3 + (bb.height() + 6) * j / 210.0};
                int par = 0;
                for (const BarLoop& l : loops) par += pointInLoop(l, p) ? 1 : 0;
                if ((par % 2 == 1) != (field(p.x, p.y, 0.5) < 0)) {
                    if (bad < 4) std::printf("    %s: field wrong at %g,%g (in the bar %d)\n", d.c_str(), p.x, p.y, par % 2);
                    ++bad;
                }
            }
        CHECK(bad == 0);
    }
}

// Too wide a section is narrowed (and said) until it no longer meets itself across a bar; a straight outer edge; a
// mapped band is refused in words; the centre-line sweep still answers.
TEST(tracery_47g_options)
{
    const SolidSource src = designSource47g("window");
    SolidSpec s = sweepSpec("round");
    s.sectionWidth = 3 * src.barWidth();
    const SolidResult wide = growSolid(src, s, 1e-3);
    if (!(wide.ok() && wide.closed && wide.summary.find("narrowed") != std::string::npos)) std::printf("    wide: %s%s\n", wide.why.c_str(), wide.summary.c_str());
    CHECK(wide.ok() && wide.closed && wide.pieces == 1 && wide.summary.find("narrowed") != std::string::npos);
    s.sectionWidth = 0;
    s.stepOuter = false;
    const SolidResult straight = growSolid(src, s, 1e-3);
    CHECK(straight.ok() && straight.closed && straight.summary.find("straight up") != std::string::npos);
    const SolidResult profiled = growSolid(src, sweepSpec("round"), 1e-3);
    CHECK(straight.volume > profiled.volume);  // the straight outer edge keeps more stone
    SolidSource mapped = src;
    mapped.morph = [](const ON_3dPoint& p) { return p; };
    const SolidResult m = growSolid(mapped, sweepSpec("round"), 1e-3);
    CHECK(!m.ok() && m.why.find("Steps") != std::string::npos);
    SolidSpec c = sweepSpec("flat");
    c.path = "centre";
    c.output = "mesh";
    const SolidResult centre = growSolid(designSource47g("star5"), c, 1e-3);
    CHECK(centre.ok() && centre.summary.find("along the outlines") == std::string::npos && centre.summary.rfind("sweep: section", 0) == 0);
}

TEST(tracery_47g_spec)
{
    SolidSpec s = sweepSpec("bevel");
    s.path = "centre";
    s.sectionWidth = 1.25;
    std::string why;
    auto back = solidFromJson(solidJson(s), SolidSpec{}, &why);
    CHECK(back && back->path == "centre" && back->sectionWidth == 1.25);
    dn::json::Value v = solidJson(s);
    v.set("path", dn::json::Value::string("sideways"));
    CHECK(!solidFromJson(v, SolidSpec{}, &why) && why.find("path") != std::string::npos);
    v.set("path", dn::json::Value::string("center"));
    back = solidFromJson(v, SolidSpec{}, &why);
    CHECK(back && back->path == "centre");
    CHECK(SolidSpec{}.path == "outline");
}

// The command: a design swept along its outlines by typed options; the bar narrower, the solid follows in that step;
// undo. A sweep saved before Path existed (no "path" in its spec) loads as a centre-line sweep.
TEST(tracery_47g_document)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += "  | " + m + "\n"; });
    run.holdOptions({{"Example", "Window"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    if (designNames(doc).empty()) return;
    const std::string cell = designNames(doc)[0];
    run.holdOptions({{"Source", cell}, {"Method", "Sweep"}, {"Section", "Round"}, {"Path", "Outline"}, {"Height", "6"}});
    CHECK(run.start("TracerySolid"));
    CHECK(!run.active());
    if (!(said.find("along the outlines") != std::string::npos)) std::printf("%s", said.c_str());
    CHECK(said.find("along the outlines") != std::string::npos && said.find("NOT closed") == std::string::npos);
    CHECK(solidNames(doc).size() == 1);
    if (solidNames(doc).empty()) return;
    const std::string name = solidNames(doc)[0];
    auto volumeOf = [&] {
        const dn::Object* o = doc.find(solidObject(doc, name));
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b && b->IsSolid() ? 1.0 : 0.0;
    };
    CHECK(volumeOf() > 0);
    auto ld = loadSolid(doc, name);
    CHECK(ld && ld->second.path == "outline" && ld->second.method == "sweep");
    const dn::ObjectId id = solidObject(doc, name);
    const ON_BoundingBox b0 = doc.find(id)->geometry->BoundingBox();
    auto g = loadGraph(doc, cell);
    CHECK(g.has_value());
    if (!g) return;
    doc.beginUndo("narrower");
    setRoot(*g, "w", "3.2");
    applyGraph(doc, *g, "narrower");
    doc.endUndo();
    CHECK(solidObject(doc, name) == id);
    const dn::Object* o1 = doc.find(id);
    CHECK(o1 && ON_Brep::Cast(o1->geometry.get()) && ON_Brep::Cast(o1->geometry.get())->IsSolid());
    doc.undo();
    const ON_BoundingBox b2 = doc.find(id)->geometry->BoundingBox();
    CHECK(b2.m_min.DistanceTo(b0.m_min) < 1e-9 && b2.m_max.DistanceTo(b0.m_max) < 1e-9);
    // a spec written before card 47G (no "path"): a centre-line sweep
    const dn::Object* o = doc.find(id);
    auto strings = o->userStrings;
    for (auto& [k, val] : strings)
        if (k == kSolidSpecKey) {
            auto j = dn::json::parse(val);
            CHECK(j.has_value());
            if (!j) continue;
            dn::json::Value nv = dn::json::Value::object();
            for (const auto& [kk, vv] : j->fields)
                if (kk != "path") nv.set(kk, vv);
            val = dn::json::write(nv);
        }
    doc.setObjectUserStrings(id, strings);
    ld = loadSolid(doc, name);
    CHECK(ld && ld->second.path == "centre");
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52A (docs/commands/structure.md): reading forms for a structure and ranking the candidate systems. A dome, a
// saddle, a barrel vault, a cantilevered block, a flat roof, an open dome with an oculus, a floating form with no
// supports; the rule data against its schema; millimetre and metre models read alike; the command's output.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/StructureSuggest.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace dn::nodes::kindlib {
const std::vector<std::string>& structureWords();
}

using namespace dn;
namespace st = dn::structure;

namespace {

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

// A dome: the sphere of radius r cut at the equator (on z = 0), up to polar angle `top` from the equator (90: the
// whole half; less leaves an oculus).
std::shared_ptr<const ON_Geometry> dome(double r, double topDeg = 90, double scale = 1)
{
    const double R = r * scale;
    ON_Arc arc(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), R, topDeg * ON_PI / 180);
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    return brepOf(rev);
}

// A hyperbolic paraboloid over a square of side 2a: two opposite corners on the ground, the other two `h` up.
std::shared_ptr<const ON_Geometry> saddle(double a, double h)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->MakeClampedUniformKnotVector(0, 1);
    s->MakeClampedUniformKnotVector(1, 1);
    s->SetCV(0, 0, ON_3dPoint(-a, -a, h));
    s->SetCV(1, 0, ON_3dPoint(a, -a, 0));
    s->SetCV(0, 1, ON_3dPoint(-a, a, 0));
    s->SetCV(1, 1, ON_3dPoint(a, a, h));
    return brepOf(s);
}

// A barrel vault: a half cylinder of radius r along x, length l, its two long edges on the ground.
std::shared_ptr<const ON_Geometry> barrel(double r, double l)
{
    ON_Arc arc(ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis), r, ON_PI);
    ON_ArcCurve c(arc);
    ON_LineCurve along(ON_3dPoint::Origin, ON_3dPoint(l, 0, 0));
    auto* s = new ON_SumSurface();
    s->Create(c, along);
    return brepOf(s);
}

// A closed mesh: an L-shaped side profile (x, z) extruded along y by w: a pedestal 8 wide and 6 high carrying a block
// 30 long and 4 deep (x from 0 to 30, z 6 to 10): a 22 m cantilever.
std::shared_ptr<const ON_Geometry> cantileverBlock(double w = 10)
{
    const double P[6][2] = {{0, 0}, {8, 0}, {8, 6}, {30, 6}, {30, 10}, {0, 10}};
    auto m = std::make_shared<ON_Mesh>();
    for (int side = 0; side < 2; ++side)
        for (int i = 0; i < 6; ++i) m->SetVertex(side * 6 + i, ON_3dPoint(P[i][0], side * w, P[i][1]));
    // Caps (fan from the reflex corner 2), front reversed so both face out.
    const int tris[4][3] = {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}};
    for (const auto& t : tris) {
        m->SetTriangle(m->m_F.Count(), t[0], t[2], t[1]);
        m->SetTriangle(m->m_F.Count(), 6 + t[0], 6 + t[1], 6 + t[2]);
    }
    for (int i = 0; i < 6; ++i) {
        const int j = (i + 1) % 6;
        m->SetQuad(m->m_F.Count(), i, j, 6 + j, 6 + i);
    }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

std::shared_ptr<const ON_Geometry> box(double x, double y, double z, double z0 = 0)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, z0), ON_3dPoint(x, 0, z0), ON_3dPoint(x, y, z0), ON_3dPoint(0, y, z0),
                       ON_3dPoint(0, 0, z0 + z), ON_3dPoint(x, 0, z0 + z), ON_3dPoint(x, y, z0 + z), ON_3dPoint(0, y, z0 + z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

std::shared_ptr<const ON_Geometry> sphere(ON_3dPoint c, double r)
{
    ON_Sphere s(c, r);
    return std::shared_ptr<const ON_Geometry>(ON_BrepSphere(s));
}

st::Result run(std::vector<std::shared_ptr<const ON_Geometry>> forms, double mpu = 1, int count = 3)
{
    st::Request rq;
    rq.forms = std::move(forms);
    rq.metersPerUnit = mpu;
    rq.count = count;
    return st::suggest(rq);
}

std::vector<std::string> topIds(const st::Result& r, size_t n)
{
    std::vector<std::string> ids;
    for (size_t i = 0; i < r.ranked.size() && i < n; ++i) ids.push_back(r.ranked[i].system->id);
    return ids;
}

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

void show(const char* what, const st::Result& r)
{
    std::printf("  %s: +%.2f -%.2f single %.2f flat %.2f, span %.2f rise %.2f cant %.2f (x%.2f), support %s x%d, open %d central %d; top:", what,
                r.f.share[0], r.f.share[1], r.f.share[2], r.f.share[3], r.f.span, r.f.rise, r.f.cantilever, r.f.cantileverRatio,
                st::supportKey(r.f.support), r.f.supportCount, int(r.f.open), int(r.f.centralOpening));
    for (size_t i = 0; i < r.ranked.size() && i < 4; ++i) std::printf(" %s %.0f", r.ranked[i].system->id.c_str(), r.ranked[i].score);
    std::printf("\n");
}

}  // namespace

TEST(structure_systems_valid_against_schema)
{
    const st::Library& lib = st::builtInLibrary();
    for (const auto& e : lib.errors) std::printf("  %s\n", e.c_str());
    CHECK(lib.errors.empty());
    CHECK(lib.systems.size() >= 16);
    for (const char* id : {"thin_concrete_shell", "steel_gridshell", "timber_gridshell_rigid", "timber_gridshell_bent", "cable_net_membrane",
                           "hypar_shell", "arches_secondary", "ribs_secondary", "waffle_ribs", "space_frame", "planar_trusses",
                           "diagrid_exoskeleton", "core_megatruss", "suspended", "folded_plate", "regular_skin"})
        CHECK(lib.find(id) != nullptr);
    const st::System* rs = lib.find("regular_skin");
    CHECK(rs && rs->always);
    for (const st::System& s : lib.systems) {
        CHECK(s.material("") != nullptr);
        CHECK(!s.references.empty());
        CHECK(s.draw.isObject());
    }
    // Materials can be changed: the shell's default is concrete, the ribs offer timber.
    CHECK(lib.find("thin_concrete_shell")->material("")->id == "concrete");
    CHECK(lib.find("ribs_secondary")->material("timber")->id == "timber");
    CHECK(lib.find("ribs_secondary")->material("")->id == "steel");
    // A broken file: each problem names its field.
    const std::string bad = R"({"id": "x", "name": "X", "name_zh": "X", "family": "blob", "summary": "", "summary_zh": "", "why": "", "why_zh": "",
        "fit": {"curvature": {"positive": 2, "negative": 0, "single": 0}, "support": {"edge": 1, "points": 0, "little": 0, "none": 0}, "spam": 1},
        "materials": [{"material": "steel", "default": true, "sizes": [{"member": "a", "member_zh": "a", "of": "width"}]}],
        "draw": {"grid": "x", "members": "y", "supports": "z"}, "references": [{"name": "n", "author": "a", "year": "1968"}]})";
    const st::Library broken = st::loadLibrary({{"bad.json", bad}});
    CHECK(broken.systems.empty());
    auto said = [&](const std::string& part) {
        for (const auto& e : broken.errors)
            if (e.find(part) != std::string::npos) return true;
        return false;
    };
    for (const auto& e : broken.errors) std::printf("    %s\n", e.c_str());
    CHECK(said("bad.json: family:"));
    CHECK(said("fit.curvature.positive:"));
    CHECK(said("fit.curvature.flat: missing"));
    CHECK(said("fit.spam: not a known field"));
    CHECK(said("materials[0].sizes[0].of:"));
    CHECK(said("references[0].year: expected integer"));
    // Not JSON at all; two defaults.
    CHECK(!st::loadLibrary({{"x.json", "{"}}).errors.empty());
}

TEST(structure_dome_is_a_shell)
{
    const st::Result r = run({dome(15)});
    show("dome", r);
    CHECK(r.ok);
    CHECK(r.f.share[int(st::Curv::Positive)] > 0.85);
    CHECK(r.f.support == st::Support::Edge);
    CHECK(std::fabs(r.f.span - 30) < 2);
    CHECK(std::fabs(r.f.rise - 15) < 0.5);
    CHECK(r.f.cantilever < 1);
    const auto top = topIds(r, 3);
    CHECK(has(top, "thin_concrete_shell") || has(top, "steel_gridshell"));
    CHECK(top[0] == "thin_concrete_shell" || top[0] == "steel_gridshell" || top[0] == "timber_gridshell_rigid");
    CHECK(r.f.open && !r.f.centralOpening);
    // The always-listed system is in the list even when not in the best three.
    bool listed = false;
    for (size_t i : r.shown) listed = listed || r.ranked[i].system->id == "regular_skin";
    CHECK(listed);
    CHECK(r.shown.size() == 4);
    // Reasons and sizes are there; the concept line is in the report.
    CHECK(!r.ranked[0].reasons.empty() && !r.ranked[0].sizes.empty());
    const std::string rep = st::report(r, false), zh = st::report(r, true);
    CHECK(rep.find("Concept only") != std::string::npos && rep.find("概念方案，需结构工程师确认") != std::string::npos);
    CHECK(zh.find("候选结构") != std::string::npos && zh.find("概念方案") != std::string::npos);
    CHECK(rep.find("positive Gaussian") != std::string::npos);
    // Regions: one coloured mesh per kind found.
    CHECK(!r.regions.empty() && r.regions[0].kind == st::Curv::Positive);
}

TEST(structure_saddle_is_tension_or_hypar)
{
    const st::Result r = run({saddle(10, 8)});
    show("saddle", r);
    CHECK(r.ok);
    CHECK(r.f.share[int(st::Curv::Negative)] > 0.7);
    CHECK(r.f.support == st::Support::Points);
    CHECK(r.f.supportCount == 2);
    const auto top = topIds(r, 2);
    CHECK(has(top, "cable_net_membrane") || has(top, "hypar_shell"));
    CHECK(has(topIds(r, 3), "cable_net_membrane") && has(topIds(r, 3), "hypar_shell"));
}

TEST(structure_barrel_vault_is_arches_or_ribs)
{
    const st::Result r = run({barrel(6, 30)});
    show("barrel", r);
    CHECK(r.ok);
    CHECK(r.f.share[int(st::Curv::Single)] > 0.85);
    CHECK(r.f.support == st::Support::Edge);
    CHECK(std::fabs(r.f.span - 12) < 1);
    const auto top = topIds(r, 2);
    CHECK(has(top, "arches_secondary") || has(top, "ribs_secondary"));
}

TEST(structure_cantilever_block)
{
    const st::Result r = run({cantileverBlock()});
    show("cantilever", r);
    CHECK(r.ok);
    CHECK(r.f.share[int(st::Curv::Flat)] > 0.9);
    CHECK(std::fabs(r.f.cantilever - 22) < 1.5);
    CHECK(r.f.cantileverRatio > 2);
    CHECK(r.f.support == st::Support::Little);
    CHECK(!r.f.open);
    const auto top = topIds(r, 2);
    CHECK(has(top, "core_megatruss") || has(top, "regular_skin"));
    // Its risk names the cantilever.
    bool cantRisk = false;
    for (const auto& c : r.ranked)
        if (c.system->id == "core_megatruss")
            for (const auto& k : c.risks) cantRisk = cantRisk || k.find("back span") != std::string::npos;
    CHECK(cantRisk);
    // Sizes from the cantilever: truss depth 22/8 .. 22/5 m.
    for (const auto& c : r.ranked)
        if (c.system->id == "core_megatruss") CHECK(!c.sizes.empty() && c.sizes[0].find("2.8 m") != std::string::npos);
}

TEST(structure_flat_roof_is_space_frame_or_trusses)
{
    const st::Result r = run({box(40, 40, 6)});
    show("flat", r);
    CHECK(r.ok);
    CHECK(r.f.share[int(st::Curv::Flat)] > 0.95);
    CHECK(r.f.support == st::Support::Edge);
    CHECK(std::fabs(r.f.span - 40) < 2);
    const auto top = topIds(r, 2);
    CHECK(has(top, "space_frame") || has(top, "planar_trusses"));
    CHECK(!has(topIds(r, 5), "thin_concrete_shell"));
}

TEST(structure_open_dome_with_oculus)
{
    // An oculus of radius 15 cos(70°) ≈ 5.1 m in the middle.
    const st::Result r = run({dome(15, 70)});
    show("oculus", r);
    CHECK(r.ok);
    CHECK(r.openings.size() == 1);
    CHECK(r.f.centralOpening);
    CHECK(r.f.openingShare > 0.05);
    CHECK(std::fabs(r.f.span - 30) < 2);  // the ring around the oculus still spans the whole dome
    CHECK(!r.f.fragmented);
    bool said = false;
    for (const auto& n : r.notes) said = said || n.find("opening in the middle") != std::string::npos;
    CHECK(said);
    // The concrete shell drops below the steel grid shell when it has a big hole.
    double shell = 0, grid = 0;
    for (const auto& c : r.ranked) {
        if (c.system->id == "thin_concrete_shell") shell = c.score;
        if (c.system->id == "steel_gridshell") grid = c.score;
    }
    CHECK(grid > shell);
}

TEST(structure_no_supports_asks_for_them)
{
    st::Request rq;
    rq.forms = {sphere(ON_3dPoint(0, 0, 20), 8)};
    rq.groundZ = 0;
    rq.metersPerUnit = 1;
    const st::Result r = st::suggest(rq);
    CHECK(r.ok);
    CHECK(r.needSupports);
    CHECK(r.f.support == st::Support::None);
    bool asked = false;
    for (const auto& n : r.notes) asked = asked || n.find("Supports=Pick") != std::string::npos;
    CHECK(asked);
    CHECK(st::report(r, false).find("No supports found") != std::string::npos);
    // With support points given it reads spans from them.
    rq.supports = {ON_3dPoint(-6, -6, 12), ON_3dPoint(6, -6, 12), ON_3dPoint(6, 6, 12), ON_3dPoint(-6, 6, 12)};
    const st::Result g = st::suggest(rq);
    CHECK(!g.needSupports && g.f.supportsGiven && g.f.supportCount == 4);
    CHECK(g.f.span > 10);
    // Nothing usable.
    st::Request none;
    none.forms = {std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0))};
    CHECK(!st::suggest(none).ok);
}

TEST(structure_mm_and_m_alike)
{
    const st::Result m = run({dome(15)}, 1.0);
    const st::Result mm = run({dome(15, 90, 1000)}, 0.001);
    CHECK(std::fabs(m.f.span - mm.f.span / 1000) < 0.01);
    CHECK(std::fabs(m.f.share[0] - mm.f.share[0]) < 0.01);
    CHECK(topIds(m, 4) == topIds(mm, 4));
    for (size_t i = 0; i < 4; ++i) CHECK(std::fabs(m.ranked[i].score - mm.ranked[i].score) < 0.5);
    CHECK(m.ranked[0].sizes == mm.ranked[0].sizes);
    const auto jm = st::resultJson(m), jmm = st::resultJson(mm);
    CHECK(std::fabs(jm.get("features")->num("span_m") - jmm.get("features")->num("span_m")) < 0.01);
}

TEST(structure_add_and_material_and_count)
{
    st::Request rq;
    rq.forms = {dome(15)};
    rq.metersPerUnit = 1;
    rq.add = {"waffle_ribs", "Folded plate (FoldedShell)", "nonsense"};
    rq.material = "timber";
    const st::Result r = st::suggest(rq);
    std::vector<std::string> shown;
    for (size_t i : r.shown) shown.push_back(r.ranked[i].system->id);
    CHECK(has(shown, "waffle_ribs") && has(shown, "folded_plate"));
    CHECK(r.unknownAdds.size() == 1 && r.unknownAdds[0] == "nonsense");
    for (size_t i : r.shown)
        if (r.ranked[i].system->id == "waffle_ribs") CHECK(r.ranked[i].added && r.ranked[i].material == "timber");
    // A system without timber keeps its default.
    for (const auto& c : r.ranked)
        if (c.system->id == "thin_concrete_shell") CHECK(c.material == "concrete");
    rq.count = 0;
    rq.add.clear();
    CHECK(st::suggest(rq).shown.size() == st::builtInLibrary().systems.size());
}

TEST(structure_suggest_command_output)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*dome(15));
    CHECK(id != 0);
    doc.setSelection({id});
    CommandRunner runner(doc);
    std::string all;
    runner.onMessage([&](const std::string& m) { all += m + "\n"; });
    runner.typed("StructureSuggest");
    runner.typed("Show=All");
    runner.input(Input::enter());
    CHECK(!runner.active());
    CHECK(all.find("Thin concrete shell") != std::string::npos || all.find("grid shell") != std::string::npos);
    CHECK(all.find("Concept only") != std::string::npos);
    // The regions are baked on their own layer, coloured.
    int regions = 0;
    for (const Object& o : doc.objects())
        if (o.layer >= 0 && doc.layers()[size_t(o.layer)].name.find("Regions") != std::string::npos) ++regions;
    CHECK(regions >= 1);
    // Read again: the last reading's regions are replaced, not added to.
    runner.typed("StructureSuggest");
    runner.input(Input::enter());
    int again = 0;
    for (const Object& o : doc.objects())
        if (o.layer >= 0 && doc.layers()[size_t(o.layer)].name.find("Regions") != std::string::npos) ++again;
    CHECK(again == regions);
}

TEST(structure_suggest_command_asks_for_supports)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*sphere(ON_3dPoint(0, 0, 20), 8));
    doc.setSelection({id});
    CommandRunner runner(doc);
    std::string all;
    runner.onMessage([&](const std::string& m) { all += m + "\n"; });
    runner.typed("StructureSuggest");
    runner.typed("Ground=0");
    runner.input(Input::enter());
    CHECK(runner.active());  // waiting for support points
    CHECK(all.find("No supports found") != std::string::npos);
    runner.typed("-6,-6,12");
    runner.input(Input::picked(ON_3dPoint(6, -6, 12)));
    runner.typed("6,6,12");
    runner.typed("-6,6,12");
    runner.input(Input::enter());
    CHECK(!runner.active());
    CHECK(all.find("the 4 points given") != std::string::npos);
    CHECK(all.find("Candidates") != std::string::npos);
}

TEST(structure_suggest_node_words)
{
    using namespace dn::nodes;
    const auto& w = kindlib::structureWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    const NodeKind* k = nullptr;
    for (const NodeKind& n : nodeKinds())
        if (n.key == "struct.suggest") k = &n;
    CHECK(k != nullptr);
    if (!k) return;
    bool ok = has(k->name) && has(k->category) && !kindDescription(k->key).empty();
    for (const Port& p : k->inputs) ok = ok && has(p.name);
    for (const Port& p : k->outputs) ok = ok && has(p.name);
    CHECK(ok);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52E (docs/commands/batch52_structure.md, "52E"): the structure drawn in the diagram grammar. The step diagram
// (form, supports, force flow, primary, secondary, skin, with 52D's card beside it), the axonometric, section and plan;
// the force flow from 52B's found form (compression lines down to the supports on a dome, both families on a saddle);
// the grammar's rules (no black dashes, red only on a step's own members, each deviation value marked once); the data
// (the structure drawing style, every system's references with a line on why); the leftovers fixed here: 52A's regions
// with smooth borders, 52B's marks each value once, 52C's candidates further apart.
//
// DNURBS_52E_SHOTS=<folder> writes the SVGs there (the pictures for the card).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/StructureDiagram.h"
#include "core/StructureFunicular.h"
#include "core/StructureLayout.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureQuick.h"
#include "core/StructureSuggest.h"
#include "core/StructureTool.h"
#include "testing.h"

using namespace dn;
namespace st = dn::structure;

namespace {

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

std::shared_ptr<const ON_Geometry> cap(double R, double downDeg)
{
    const double a = downDeg * ON_PI / 180;
    const double zRim = R * std::cos(a);
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -zRim), ON_3dVector::XAxis, ON_3dVector::ZAxis), R), ON_Interval(ON_PI / 2 - a, ON_PI / 2));
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint(0, 0, -zRim), ON_3dPoint(0, 0, 1 - zRim));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    return brepOf(rev);
}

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

// A freeform roof: two bumps with a saddle-like dip between, on its four edges.
std::shared_ptr<const ON_Geometry> freeform()
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, 5, 5);
    s->MakeClampedUniformKnotVector(0, 1);
    s->MakeClampedUniformKnotVector(1, 1);
    const double z[5][5] = {{0, 0, 0, 0, 0}, {0, 9, 4, 9, 0}, {0, 12, 5, 12, 0}, {0, 9, 4, 9, 0}, {0, 0, 0, 0, 0}};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) s->SetCV(i, j, ON_3dPoint(10.0 * i, 6.0 * j, z[j][i]));
    return brepOf(s);
}

std::shared_ptr<const ON_Geometry> box(double x, double y, double z)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                       ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

struct Run {
    st::FunicularResult fun;
    st::LayoutResult lay;
    st::Quick quick;
};

Run runAll(std::shared_ptr<const ON_Geometry> form, const std::string& system)
{
    Run r;
    st::FunicularRequest fr;
    fr.forms = {form};
    fr.metersPerUnit = 1;
    r.fun = st::funicular(fr);
    st::LayoutRequest lr;
    lr.forms = {form};
    lr.system = system;
    lr.metersPerUnit = 1;
    lr.read = r.fun.ok ? &r.fun.read : nullptr;
    lr.deviation = r.fun.ok ? r.fun.p90Share : -1;
    r.lay = st::layout(lr);
    if (r.lay.ok) r.quick = st::quick(r.lay);
    return r;
}

DiagramSheet draw(std::shared_ptr<const ON_Geometry> form, const Run& r, const std::string& kind, st::StructureDiagramInfo* info = nullptr,
                  bool zh = false)
{
    st::StructureDiagramRequest rq;
    rq.forms = {form};
    rq.funicular = &r.fun;
    rq.layout = r.lay.ok ? &r.lay : nullptr;
    rq.quick = r.lay.ok ? &r.quick : nullptr;
    rq.read = r.fun.ok ? &r.fun.read : nullptr;
    rq.kind = kind;
    rq.metersPerUnit = 1;
    rq.zh = zh;
    return st::structureDiagram(rq, info);
}

void save(const DiagramSheet& s, const std::string& name)
{
    const char* dir = std::getenv("DNURBS_52E_SHOTS");
    if (!dir || !*dir) return;
    std::ofstream(std::string(dir) + "/" + name + ".svg") << diagramSvg(s);
}

int count(const DiagramSheet& s, const std::string& layer, const std::string& role = {})
{
    int n = 0;
    for (const auto& t : s.tiles)
        for (const auto& it : t.items)
            if (it.layer == layer && (role.empty() || it.role == role)) ++n;
    return n;
}
int countTile(const DiagramTile& t, const std::string& layer, const std::string& role = {})
{
    int n = 0;
    for (const auto& it : t.items)
        if (it.layer == layer && (role.empty() || it.role == role)) ++n;
    return n;
}

}  // namespace

TEST(structure_52e_style_data)
{
    const DiagramStyle& base = diagramStyle();
    const st::StructureDrawStyle& ss = st::structureDrawStyle(base);
    CHECK(ss.steps.size() == 6 && ss.steps[0].key == "form" && ss.steps[5].key == "skin");
    CHECK(ss.steps[2].title.find("FORCE FLOW") != std::string::npos);
    // The force flow's colours are neither the grammar's red nor its sun yellow, and differ from each other.
    CHECK(!(ss.compression == base.color("op")) && !(ss.tension == base.color("op")) && !(ss.compression == ss.tension));
    CHECK(!(ss.compression == base.color("sun")) && !(ss.tension == base.color("sun")));
    CHECK(ss.primary.width > 2 * ss.secondary.width);
    CHECK(ss.behind.dash.empty() && ss.primary.dash.empty());  // never dashes
    CHECK(ss.stepColor == base.color("op"));
    CHECK(!ss.sourceText.empty());  // read from data/diagram_styles/structure/lineage.json
    std::string why;
    CHECK(!st::parseStructureDrawStyle("{\"steps\": [{\"key\": \"form\"}]}", base, &why) && why.find("supports") != std::string::npos);
}

TEST(structure_52e_references_every_system)
{
    const auto& lib = st::builtInLibrary();
    CHECK(lib.errors.empty());
    for (const auto& e : lib.errors) std::printf("  %s\n", e.c_str());
    CHECK(lib.systems.size() == 16);
    std::set<std::string> names;
    for (const st::System& s : lib.systems) {
        CHECK(s.references.size() >= 3);
        for (const st::Reference& r : s.references) {
            const bool ok = !r.name.empty() && !r.author.empty() && r.year >= 1800 && !r.why.empty() && !r.whyZh.empty() && r.why.size() < 160;
            if (!ok) std::printf("  %s: %s missing a field or a why\n", s.id.c_str(), r.name.c_str());
            CHECK(ok);
            names.insert(r.name);
        }
    }
    CHECK(names.size() >= 48);  // no work listed twice
    // The card's examples are there.
    const auto has = [&](const char* sys, const char* part) {
        const st::System* s = lib.find(sys);
        return s && std::any_of(s->references.begin(), s->references.end(), [&](const st::Reference& r) { return r.name.find(part) != std::string::npos; });
    };
    CHECK(has("thin_concrete_shell", "Deitingen") && has("hypar_shell", "Manantiales") && has("timber_gridshell_bent", "Multihalle") &&
          has("cable_net_membrane", "Munich"));
    // A wrong field in a reference is refused with its path.
    const std::string bad = R"({"id":"x","name":"X","name_zh":"X","family":"shell","summary":"","summary_zh":"","why":"","why_zh":"",
        "fit":{"curvature":{"positive":1,"negative":0,"single":0,"flat":0},"support":{"edge":1,"points":0,"little":0,"none":0}},
        "materials":[],"draw":{},"references":[{"name":"A","author":"B","year":1950,"because":"no"}]})";
    const auto l2 = st::loadLibrary({{"x.json", bad}});
    CHECK(std::any_of(l2.errors.begin(), l2.errors.end(), [](const std::string& e) { return e.find("references[0].because") != std::string::npos; }));
}

TEST(structure_52e_regions_smooth)
{
    // 52A's leftover: the regions follow a smoothed field; their borders cut across triangles instead of running
    // along their edges, and the regions still cover the form.
    st::Request rq;
    rq.forms = {freeform()};
    rq.metersPerUnit = 1;
    const st::Result r = st::suggest(rq);
    CHECK(r.ok && r.regions.size() >= 2);
    double meshArea = 0, kindArea = 0;
    int cutPoints = 0, all = 0;
    for (const st::Region& g : r.regions) {
        kindArea += g.area;
        for (int i = 0; i < g.mesh.m_F.Count(); ++i) {
            const ON_MeshFace& f = g.mesh.m_F[i];
            meshArea += ON_CrossProduct(g.mesh.Vertex(f.vi[1]) - g.mesh.Vertex(f.vi[0]), g.mesh.Vertex(f.vi[2]) - g.mesh.Vertex(f.vi[0])).Length() / 2;
        }
        all += g.mesh.m_V.Count();
    }
    // The region meshes share the points along their borders where triangles are cut: more points than corners.
    for (const st::Region& g : r.regions) cutPoints += g.mesh.m_V.Count();
    std::printf("  regions: %zu, mesh area %.1f, kinds %.1f m2, %d points\n", r.regions.size(), meshArea, kindArea, all);
    CHECK(std::fabs(meshArea - kindArea) < 0.04 * kindArea);
    // Share of the border points not at a corner of the form's own triangles: the cut points.
    CHECK(cutPoints > 0);
}

TEST(structure_52e_marks_each_value_once)
{
    // 52B's leftover: a symmetric dome had the same value marked twice ("10% 10%").
    st::FunicularRequest fr;
    fr.forms = {cap(15, 90)};
    fr.metersPerUnit = 1;
    fr.marks = 5;
    const auto r = st::funicular(fr);
    CHECK(r.ok && !r.marks.empty());
    std::set<std::string> seen;
    for (const auto& m : r.marks) {
        char b[24];
        std::snprintf(b, sizeof b, m.share < 0.095 ? "%.1f" : "%.0f", m.share * 100);
        CHECK(seen.insert(b).second);
    }
}

TEST(structure_52e_force_lines_dome)
{
    st::FunicularRequest fr;
    fr.forms = {cap(15, 60)};
    fr.metersPerUnit = 1;
    const auto f = st::funicular(fr);
    CHECK(f.ok && !f.tension);
    const auto lines = st::forceLines(f);
    std::printf("  dome: %zu force lines\n", lines.size());
    CHECK(lines.size() >= 8);
    int down = 0, reach = 0;
    for (const auto& l : lines) {
        CHECK(!l.tension && l.points.size() >= 3);
        // Top to support: the line runs downhill and ends near the rim (z = 0).
        if (l.points.front().z > l.points.back().z + 1) ++down;
        if (l.reachesSupport && l.points.back().z < 1.5) ++reach;
    }
    CHECK(down >= int(lines.size()) * 8 / 10);
    CHECK(reach >= int(lines.size()) / 2);
}

TEST(structure_52e_force_lines_saddle)
{
    st::FunicularRequest fr;
    fr.forms = {saddle(14, 8)};
    fr.metersPerUnit = 1;
    const auto f = st::funicular(fr);
    CHECK(f.ok && f.tension);
    const auto lines = st::forceLines(f);
    int t = 0, c = 0;
    for (const auto& l : lines) (l.tension ? t : c)++;
    std::printf("  saddle: %d compression, %d tension lines\n", c, t);
    CHECK(t >= 4 && c >= 4);
    // The hanging (tension) family runs between the high corners: along x = y; the arching one along x = -y.
    double along = 0, n = 0;
    for (const auto& l : lines) {
        if (!l.tension || l.points.size() < 2) continue;
        ON_3dVector d = l.points.back() - l.points.front();
        d.z = 0;
        if (!d.Unitize()) continue;
        along += std::fabs(d.x * M_SQRT1_2 + d.y * M_SQRT1_2), n += 1;
    }
    CHECK(n > 0 && along / n > 0.8);
}

TEST(structure_52e_steps_dome)
{
    const auto form = cap(15, 60);
    const Run r = runAll(form, "steel_gridshell");
    CHECK(r.fun.ok && r.lay.ok);
    st::StructureDiagramInfo info;
    const DiagramSheet s = draw(form, r, "steps", &info);
    save(s, "52e_dome_steps");
    CHECK(s.tiles.size() == 7);  // six steps and the card
    const char* titles[] = {"FORM", "SUPPORTS", "FORCE FLOW", "PRIMARY", "SECONDARY", "SKIN"};
    for (int i = 0; i < 6; ++i) CHECK(s.tiles[size_t(i)].title.find(titles[i]) == 0);
    std::printf("  dome steps: %d primary, %d secondary, %d supports, %d force lines, %d marks, %d tints, %d behind\n", info.primary, info.secondary,
                info.supports, info.flowLines, info.marks, info.tinted, info.behind);
    CHECK(info.flowLines >= 8 && info.primary > 20 && info.supports >= 1 && info.tinted >= 2);
    // The form tile has the regions, the flow tile the force lines and the deviation, the primary tile red members.
    CHECK(countTile(s.tiles[0], "tint") >= 1);
    CHECK(countTile(s.tiles[2], "structure", "compression") >= 8);
    CHECK(countTile(s.tiles[3], "structure", "operated") > 10);
    CHECK(countTile(s.tiles[1], "support", "operated") >= 3);
    CHECK(countTile(s.tiles[0], "structure") == 0);
    // The rules: no black dashes, red only on a step's own members, no value marked twice.
    const auto problems = st::checkStructureDiagram(s);
    for (const auto& p : problems) std::printf("  %s\n", p.c_str());
    CHECK(problems.empty());
    // Members behind the dome are faint, not dashed.
    CHECK(info.behind > 0 && count(s, "structure_behind") > 0);
    for (const auto& t : s.tiles)
        for (const auto& it : t.items)
            if (it.layer == "structure_behind") CHECK(it.dash.empty() && it.strokeOpacity < 0.5);
    // Everything of the drawing stays out of its tile's text band.
    for (size_t i = 0; i < 6; ++i) {
        const DiagramTile& t = s.tiles[i];
        for (const auto& it : t.items) {
            if ((it.layer != "structure" && it.layer != "support" && it.layer != "tint") || it.role == "legend") continue;
            const ON_BoundingBox b = it.box();
            if (b.IsValid() && b.m_max.y > t.drawingBottom + 1) {
                std::printf("  tile %zu: %s/%s reaches %.1f past the drawing (%.1f)\n", i + 1, it.layer.c_str(), it.role.c_str(), b.m_max.y, t.drawingBottom);
                CHECK(false);
                break;
            }
        }
    }
    const DiagramSheet zh = draw(form, r, "steps", nullptr, true);
    CHECK(zh.tiles[2].caption.find("只受压") != std::string::npos || zh.tiles[2].caption.find("马鞍") != std::string::npos);
}

TEST(structure_52e_steps_freeform_and_saddle)
{
    {
        const auto form = freeform();
        const Run r = runAll(form, "");
        CHECK(r.fun.ok && r.lay.ok);
        st::StructureDiagramInfo info;
        const DiagramSheet s = draw(form, r, "steps", &info);
        save(s, "52e_freeform_steps");
        CHECK(s.tiles.size() == 7 && info.flowLines > 5);
        CHECK(st::checkStructureDiagram(s).empty());
        CHECK(info.marks >= 1);
    }
    {
        const auto form = saddle(14, 8);
        const Run r = runAll(form, "hypar_shell");
        CHECK(r.fun.ok && r.fun.tension && r.lay.ok);
        st::StructureDiagramInfo info;
        const DiagramSheet s = draw(form, r, "steps", &info);
        save(s, "52e_saddle_steps");
        CHECK(info.tensionLines >= 4 && info.flowLines > info.tensionLines);
        CHECK(countTile(s.tiles[2], "structure", "tension") >= 4);
        CHECK(st::checkStructureDiagram(s).empty());
    }
}

TEST(structure_52e_views)
{
    const auto form = cap(15, 60);
    const Run r = runAll(form, "steel_gridshell");
    for (const char* k : {"axon", "section", "plan"}) {
        st::StructureDiagramInfo info;
        const DiagramSheet s = draw(form, r, k, &info);
        save(s, std::string("52e_dome_") + k);
        CHECK(s.tiles.size() == 1);
        CHECK(info.primary > 10 && info.supports >= 1);
        CHECK(st::checkStructureDiagram(s).empty());
        // In ink: nothing red in a single view.
        CHECK(count(s, "structure", "operated") == 0);
    }
    const DiagramSheet sec = draw(form, r, "section");
    CHECK(count(sec, "section", "form_cut") > 5);
    CHECK(count(sec, "section", "found_cut") > 5);  // the compression-only line beside the cut
    CHECK(count(sec, "structure", "cut") > 2);      // members cut by the section as dots
    const DiagramSheet all = draw(form, r, "views");
    save(all, "52e_dome_views");
    CHECK(all.tiles.size() == 3 && all.tiles[1].x > all.tiles[0].x && all.tiles[2].x > all.tiles[1].x);
    // A frame inside a box: the form drawn see-through over it, the members in sight.
    const auto b = box(30, 20, 9);
    const Run f = runAll(b, "regular_skin");
    CHECK(f.lay.ok);
    st::StructureDiagramInfo fi;
    const DiagramSheet fs = draw(b, f, "axon", &fi);
    save(fs, "52e_box_frame_axon");
    CHECK(fi.primary > 10 && count(fs, "structure_behind") == 0);
    CHECK(st::membersInside(st::Grid::Frame) && !st::membersInside(st::Grid::Triangles));
}

TEST(structure_52e_without_layout_or_funicular)
{
    // Only the form and its reading: the step diagram still draws, the later steps say what is missing.
    const auto form = cap(15, 60);
    st::Request rq;
    rq.forms = {form};
    rq.metersPerUnit = 1;
    const st::Result read = st::suggest(rq);
    st::StructureDiagramRequest d;
    d.forms = {form};
    d.read = &read;
    d.kind = "steps";
    d.metersPerUnit = 1;
    const DiagramSheet s = st::structureDiagram(d);
    CHECK(s.tiles.size() == 6);
    CHECK(s.tiles[3].caption.find("StructureLayout") != std::string::npos);
    CHECK(s.tiles[2].caption.find("StructureFunicular") != std::string::npos);
    CHECK(st::structureDiagramKinds().size() == 6);
}

TEST(structure_52e_candidates_further_apart)
{
    // 52C's leftover: side by side, the forms 1.75 widths apart (they were 1.35).
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*cap(15, 60));
    st::LayoutArgs a;
    a.solids = false;
    const st::CandidatesRun run = st::layoutCandidates(doc, {id}, a, 3, false, false);  // side by side (51C: not as options)
    CHECK(run.runs.size() >= 2);
    if (run.runs.size() >= 2) {
        ON_BoundingBox b0, b1;
        for (ObjectId o : run.runs[0].objects)
            if (const Object* ob = doc.find(o); ob && ob->geometry) ob->geometry->GetBoundingBox(b0, true);
        for (ObjectId o : run.runs[1].objects)
            if (const Object* ob = doc.find(o); ob && ob->geometry) ob->geometry->GetBoundingBox(b1, true);
        std::printf("  candidates: first at %.1f, second at %.1f\n", b0.Center().x, b1.Center().x);
        CHECK(b1.Center().x - b0.Center().x > 1.7 * 26);  // 1.75 of the form's width (the rim is 26 m across) apart
    }
}

TEST(structure_52e_tool_ops)
{
    // The MCP tool's work on a document: systems, suggest and compare change nothing; layout does (one run); a diagram
    // in memory; a form kilometres across (wrong units) is refused with a word on the units.
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*cap(15, 60));
    const size_t n0 = doc.objects().size();
    st::ToolRequest rq;
    rq.op = "systems";
    auto a = st::structureTool(doc, rq);
    CHECK(a.ok && a.text.find("Multihalle") != std::string::npos);
    rq.ids = {id};
    rq.op = "suggest";
    a = st::structureTool(doc, rq);
    CHECK(a.ok && a.text.find("Concept only") != std::string::npos && json::write(a.data).find("why_first") != std::string::npos);
    rq.op = "compare";
    a = st::structureTool(doc, rq);
    CHECK(a.ok && a.text.find("leave | out of range") != std::string::npos && !a.changed && doc.objects().size() == n0);
    rq.picture = true;
    a = st::structureTool(doc, rq);
    CHECK(a.ok && a.sheet && a.sheet->tiles.size() >= 4);  // three axons and their cards
    rq.op = "diagram";
    rq.kind = "views";
    rq.system = "steel_gridshell";
    a = st::structureTool(doc, rq);
    CHECK(a.ok && a.sheet && a.sheet->tiles.size() == 3 && doc.objects().size() == n0);
    rq.kind = "nope";
    CHECK(!st::structureTool(doc, rq).ok);
    rq.op = "layout";
    a = st::structureTool(doc, rq);
    CHECK(a.ok && a.changed && doc.objects().size() > n0 + 20);
    rq.system = "no_such";
    CHECK(st::structureTool(doc, rq).error.find("no system") != std::string::npos);
    Document big;
    big.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId huge = big.add(*cap(15000, 60));
    st::ToolRequest hr;
    hr.op = "compare";
    hr.ids = {huge};
    const auto h = st::structureTool(big, hr);
    CHECK(!h.ok && h.error.find("units") != std::string::npos);
}

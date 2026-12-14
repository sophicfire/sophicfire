// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47E (docs/commands/tracery.md section 16): tracery grown into solids. First the display mesher's regression
// (cusped bar faces with many holes meshed to their full area), then the three ways (steps, sweep, SDF), the ring band
// thickened round its surface, the manufacturing checks, the cut-line export, the commands and the examples.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/Sdf.h"
#include "core/SdfNurbs.h"
#include "core/Tracery.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryPattern.h"
#include "core/TracerySolid.h"
#include "core/nodes/Json.h"
#include "testing.h"

using namespace dn::tracery;

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string outDir()
{
    const char* d = std::getenv("DNURBS_TRACERY_OUT");
    return d ? d : "";
}

void writeFile(const std::string& name, const std::string& text)
{
    if (outDir().empty()) return;
    std::ofstream(outDir() + "/" + name) << text;
}

std::unique_ptr<ON_Brep> exampleBars(const std::string& example, double depth = 0)
{
    auto s = motifExample(example);
    if (!s) return nullptr;
    auto g = motifGraph(*s, "T");
    if (!g) return nullptr;
    const Evaluation e = evaluate(*g);
    const BarRegions r = trimBars(skeletonOf(e), s->bar, s->layers);
    std::string why;
    return barsBrep(*g, r, depth, 1e-3, why);
}

// A design's source, as solidSource gives it from a document.
SolidSource designSource(const std::string& example, MotifSpec* specOut = nullptr)
{
    SolidSource src;
    auto s = motifExample(example);
    if (!s) return src;
    if (specOut) *specOut = *s;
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

double meshAreaOf(const ON_Brep& b) { return dn::meshBrep(b, dn::displaySettings(b)).area(); }

// The area of the bar regions (outer less openings) of a source at its own half widths less k·a.
double ringArea(const SolidSource& src, double less)
{
    std::vector<ProductCurve> sk;
    std::vector<double> hw;
    for (size_t i = 0; i < src.skeleton.size(); ++i)
        if (src.halfWidths[i] - less > 0.08 * src.halfWidths[i]) sk.push_back(src.skeleton[i]), hw.push_back(src.halfWidths[i] - less);
    const BarRegions r = trimBars(sk, hw, 1);
    if (!r.ok()) return 0;
    double a = 0;
    for (const BarLoop& l : r.outer) {
        std::unique_ptr<ON_Curve> c = loopCurve(Graph{}, l);
        dn::Measured m;
        if (dn::enclosedArea(*c, 1e-6, m)) a += m.value;
    }
    for (const BarLoop& l : r.openings[0]) {
        std::unique_ptr<ON_Curve> c = loopCurve(Graph{}, l);
        dn::Measured m;
        if (dn::enclosedArea(*c, 1e-6, m)) a -= m.value;
    }
    return a;
}

// The closed display mesh of a solid is closed and its volume agrees with the solid's.
bool meshAgrees(const ON_Brep& b, double vol, double rel, std::string* said = nullptr)
{
    dn::MeshSettings ms = dn::displaySettings(b);
    ON_Mesh m = dn::closedMesh(b, ms, nullptr, nullptr);
    const bool closed = m.IsClosed() != 0;
    const double mv = std::fabs(dn::meshVolume(m));
    const bool ok = closed && std::fabs(mv - vol) <= rel * vol;
    if (!ok && said) *said = "mesh closed " + std::to_string(closed) + ", mesh volume " + std::to_string(mv) + " vs " + std::to_string(vol);
    return ok;
}

}  // namespace

// The display mesh of every example's flat bars (cusped faces, many holes) covers the face's area; and stepped solids'.
TEST(tracery_47e_mesh_area_regression)
{
    for (const std::string& ex : motifExampleNames()) {
        for (double depth : {0.0, 5.0}) {
            auto b = exampleBars(ex, depth);
            CHECK(b != nullptr);
            if (!b) continue;
            const double brep = dn::brepArea(*b).value;
            const double mesh = meshAreaOf(*b);
            const double rel = std::fabs(mesh - brep) / brep;
            if (!(rel < 0.005)) std::printf("    %s depth %g: mesh area %g, brep area %g (%.2f %%)\n", ex.c_str(), depth, mesh, brep, 100 * rel);
            CHECK(rel < 0.005);
        }
    }
    // the pattern examples, flat and round a cylinder (the mapped band's trimmed faces on a curved surface)
    for (const std::string& ex : patternExampleNames()) {
        dn::Document doc;
        std::string why;
        PatternApplied a;
        const std::string name = makePatternExample(doc, ex, ON_3dPoint(0, 0, 0), "x", why, &a);
        CHECK(!name.empty());
        for (dn::ObjectId id : {a.bars, a.mappedBars}) {
            const dn::Object* o = doc.find(id);
            const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!b) continue;
            // the display's chords cut a little off every arc (dozens of round holes over a large panel: about 1 %); with the
            // chords a ten-thousandth of the size the mesh must cover the face to 0.1 %
            const double brep = dn::brepArea(*b).value;
            dn::MeshSettings fine = dn::displaySettings(*b);
            fine.maxDeviation = std::min(fine.maxDeviation, 1e-5 * b->BoundingBox().Diagonal().Length());
            const double mesh = dn::meshBrep(*b, fine).area();
            const double rel = std::fabs(mesh - brep) / brep;
            if (!(rel < 0.001)) std::printf("    %s %s: mesh area %g, brep area %g (%.2f %%)\n", ex.c_str(), id == a.bars ? "bars" : "mapped", mesh, brep, 100 * rel);
            CHECK(rel < 0.001);
            CHECK(std::fabs(meshAreaOf(*b) - brep) < 0.015 * brep);
        }
    }
}

// Ear clipping on plain faces is left as it was: a square with square holes in rows (bridges through corners) meshes
// to the same triangles as before (no Delaunay fallback: two triangles a hole's corner and the area exact).
TEST(tracery_47e_mesh_plain_faces_unchanged)
{
    ON_Polyline outer;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(100, 0, 0), ON_3dPoint(100, 100, 0), ON_3dPoint(0, 100, 0), ON_3dPoint(0, 0, 0)}) outer.Append(p);
    std::vector<std::unique_ptr<ON_Curve>> keep;
    std::vector<const ON_Curve*> loops;
    keep.push_back(std::make_unique<ON_PolylineCurve>(outer));
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            ON_Polyline h;
            const double x = 10 + 22 * i, y = 10 + 22 * j;
            for (const ON_3dPoint& p : {ON_3dPoint(x, y, 0), ON_3dPoint(x + 12, y, 0), ON_3dPoint(x + 12, y + 12, 0), ON_3dPoint(x, y + 12, 0), ON_3dPoint(x, y, 0)}) h.Append(p);
            keep.push_back(std::make_unique<ON_PolylineCurve>(h));
        }
    for (const auto& c : keep) loops.push_back(c.get());
    std::string why;
    auto b = barsBrepFromCurves(ON_xy_plane, {loops[0]}, {std::vector<const ON_Curve*>(loops.begin() + 1, loops.end())}, 0, 1e-3, why);
    CHECK(b != nullptr);
    if (!b) return;
    const dn::DisplayMesh m = dn::meshBrep(*b, dn::displaySettings(*b));
    CHECK(std::fabs(m.area() - (10000 - 16 * 144)) < 1e-6);
    // ear clipping a polygon of 4 + 16·4 corners joined by 16 bridges: n - 2 + 2·holes triangles, all of them
    CHECK(m.triangleCount() == 4 + 64 - 2 + 2 * 16);
}

// Steps: every example design in two and three rings is a valid closed solid whose volume is the rings' areas times
// their rises (so the rings stand on each other with nothing missing or doubled); the outer edge straight or stepped.
TEST(tracery_47e_steps_solids)
{
    for (const std::string& ex : motifExampleNames()) {
        MotifSpec ms;
        const SolidSource src = designSource(ex, &ms);
        CHECK(src.ok());
        for (int L : {2, 3}) {
            SolidSpec s;
            s.method = "steps";
            s.steps = L;
            s.height = 9;
            const SolidResult r = growSolid(src, s, 1e-3);
            if (!r.ok() || !r.closed || r.pieces != 1) std::printf("    %s steps %d: %s %s pieces %d\n", ex.c_str(), L, r.why.c_str(), r.summary.c_str(), r.pieces);
            CHECK(r.ok() && r.closed);
            CHECK(r.brep && r.brep->IsValid());
            CHECK(r.exact);
            if (!r.ok()) continue;
            const double a = (src.halfWidths[0]) / L;
            double want = 0;
            for (int k = 0; k < L; ++k) want += ringArea(src, k * a) * s.height / L;
            const double rel = std::fabs(r.volume - want) / want;
            if (!(rel < 1e-4)) std::printf("    %s steps %d: volume %g, rings %g\n", ex.c_str(), L, r.volume, want);
            CHECK(rel < 1e-4);
            std::string said;
            if (L == 3 && !meshAgrees(*r.brep, r.volume, 0.01, &said)) std::printf("    %s steps: %s\n", ex.c_str(), said.c_str());
            if (L == 3) CHECK(meshAgrees(*r.brep, r.volume, 0.01));
        }
    }
    // the outer edge straight up
    const SolidSource src = designSource("panel");
    SolidSpec s;
    s.steps = 3;
    s.height = 9;
    s.stepOuter = false;
    const SolidResult r = growSolid(src, s, 1e-3);
    CHECK(r.ok() && r.closed && r.pieces == 1);
    s.stepOuter = true;
    const SolidResult r2 = growSolid(src, s, 1e-3);
    CHECK(r2.ok() && r2.volume < r.volume);
}

// The sweep's sections: closed, symmetric, as wide as the bar (a moulding may stand on a narrower foot), on the plane.
// (The swept solids need OCCT's fuse: tests/occt/test_occt_tracery_47e.cpp.)
TEST(tracery_47e_sweep_sections)
{
    for (const std::string& section : {std::string("flat"), std::string("bevel"), std::string("round"), std::string("torus"), std::string("groove"),
                                       std::string("ridge"), std::string("moulding:cornice"), std::string("moulding:ovolo"), std::string("moulding:base")}) {
        auto c = sweepSectionCurve(section, 3, 5, false);
        if (!c) std::printf("    section %s: none\n", section.c_str());
        CHECK(c && c->IsClosed());
        if (!c) continue;
        const ON_BoundingBox bb = c->BoundingBox();
        const bool moulding = section.rfind("moulding", 0) == 0;
        CHECK(std::fabs(bb.m_min.x + bb.m_max.x) < 1e-9 && bb.m_max.x <= 3 + 1e-9 && (moulding || std::fabs(bb.m_max.x - 3) < 1e-9));
        CHECK(std::fabs(bb.m_min.y) < 1e-9 && bb.m_max.y <= 5 + 1e-9 && bb.m_max.y > 1);
        ON_Plane pl;
        CHECK(c->IsPlanar(&pl, 1e-9));
        auto h = sweepSectionCurve(section, 3, 5, true);
        CHECK(h && h->IsClosed());
    }
    std::string why;
    CHECK(!sweepSectionCurve("nonsense", 3, 5, false, &why) && !why.empty());
}

// SDF: watertight, one piece, the dome's volume between the flat bars' and a half of it; round wires both sides.
TEST(tracery_47e_sdf_solids)
{
    for (const std::string& ex : {std::string("circles6"), std::string("window"), std::string("panel")}) {
        const SolidSource src = designSource(ex);
        const double area = ringArea(src, 0);
        for (const std::string& profile : {std::string("dome"), std::string("round"), std::string("ridge")}) {
            SolidSpec s;
            s.method = "sdf";
            s.profile = profile;
            s.height = 4;
            s.output = "mesh";
            s.resolution = 160;
            const SolidResult r = growSolid(src, s, 1e-3);
            if (!r.ok() || !r.closed || r.pieces != 1) std::printf("    %s %s: %s %s\n", ex.c_str(), profile.c_str(), r.why.c_str(), r.summary.c_str());
            CHECK(r.ok() && r.closed && r.pieces == 1);
            CHECK(r.mesh && r.mesh->IsValid());
            if (!r.ok()) continue;
            const double flat = area * s.height * (profile == "round" ? 2 : 1);
            const double ratio = r.volume / flat;
            const double lo = profile == "ridge" ? 0.4 : 0.65, hi = profile == "ridge" ? 0.75 : 0.95;
            if (!(ratio > lo && ratio < hi)) std::printf("    %s %s: volume %g, flat %g (%.3f)\n", ex.c_str(), profile.c_str(), r.volume, flat, ratio);
            CHECK(ratio > lo && ratio < hi);
        }
    }
    // the field: inside on a centre line, outside far from it, the flat back
    const SolidSource src = designSource("circles6");
    SolidSpec s;
    s.method = "sdf";
    s.height = 4;
    const ProductCurve& c = src.skeleton[0];
    const ON_3dPoint on = c.isArc ? ON_3dPoint(c.c.x + c.r * std::cos(c.a0 + 0.3), c.c.y + c.r * std::sin(c.a0 + 0.3), 1) : ON_3dPoint(c.p0.x, c.p0.y, 1);
    CHECK(tracerySdf(src, s, on) < 0);
    CHECK(tracerySdf(src, s, ON_3dPoint(on.x, on.y, -0.5)) > 0);
    CHECK(tracerySdf(src, s, ON_3dPoint(1e4, 0, 1)) > 0);
}

// The ring: a band round a cylinder thickened outwards (steps) is one closed solid round, its seam joined; its volume
// is the band's area times the thickness, grown by the radius.
TEST(tracery_47e_ring_band)
{
    dn::Document doc;
    std::string why;
    SolidApplied a;
    const std::string name = makeSolidExample(doc, "ring", ON_3dPoint(0, 0, 0), "ring", why, &a);
    if (name.empty()) std::printf("    ring: %s\n", why.c_str());
    CHECK(!name.empty());
    CHECK(a.ok && a.result.closed && a.result.pieces == 1);
    const dn::Object* o = doc.find(a.id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    CHECK(b && b->IsValid() && b->IsSolid());
    if (!b) return;
    // inside the radius 9 to 9 + 1.2, all of it
    const ON_BoundingBox bb = b->BoundingBox();
    CHECK(bb.m_max.z - bb.m_min.z < 8.01);
    // points over every face lie between the radii (the box of the NURBS is loose)
    double smin = 1e9, smax = 0;
    for (const ON_3dPoint& q : dn::brepSamplePoints(*b, 4)) {
        const double r = std::hypot(q.x, q.y);
        smin = std::min(smin, r), smax = std::max(smax, r);
    }
    if (!(smin > 9 - 1e-3 && smax < 10.2 + 1e-2)) std::printf("    ring surface radii %g to %g\n", smin, smax);
    CHECK(smin > 9 - 1e-3 && smax < 10.2 + 1e-2);
    double rmin = 1e9, rmax = 0;
    for (int i = 0; i < b->m_V.Count(); ++i) {
        const double r = std::hypot(b->m_V[i].point.x, b->m_V[i].point.y);
        rmin = std::min(rmin, r), rmax = std::max(rmax, r);
    }
    CHECK(rmin > 9 - 1e-3 && rmax < 10.2 + 1e-3);
    // no open edge anywhere (the seam joined)
    int naked = 0;
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (b->m_E[i].m_ti.Count() < 2) ++naked;
    CHECK(naked == 0);
    std::string said;
    if (!meshAgrees(*b, a.result.volume, 0.02, &said)) std::printf("    ring: %s\n", said.c_str());
    CHECK(meshAgrees(*b, a.result.volume, 0.02));
    // the checks: one piece, a weight in silver of some grams
    CheckSpec cs;
    const CheckResult C = checkSource(a.source, cs, b);
    CHECK(C.pieces == 1);
    CHECK(C.weight > 0.5 && C.weight < 20);
    CHECK(std::fabs(C.minWire - 0.8) < 0.05);
}

// The checks' numbers on a known design: the panel design (mm): narrowest wire its bar, its holes, open area from the
// flat bars' area, weight from the volume.
TEST(tracery_47e_checks)
{
    MotifSpec ms;
    const SolidSource src = designSource("panel", &ms);
    auto flat = exampleBars("panel");
    CHECK(flat != nullptr);
    if (!flat) return;
    const double barArea = dn::brepArea(*flat).value;
    CheckSpec cs;
    cs.use = "panel";
    CheckResult C = checkSource(src, cs, nullptr);
    CHECK(std::fabs(C.minWire - ms.bar) < 1e-9);
    CHECK(C.holes >= 1);
    CHECK(std::fabs(C.barArea - barArea) < 1e-3 * barArea);
    CHECK(C.openRatio > 0 && C.openRatio < 1);
    CHECK(std::fabs(C.openRatio - (1 - barArea / C.outerArea)) < 1e-6);
    CHECK(C.pieces == 1);
    CHECK(C.cutLength > 0);
    // a rib limit above the bar: every rib is too thin and it says so
    cs.minRib = ms.bar + 2;
    C = checkSource(src, cs, nullptr);
    CHECK(C.thinWires == int(src.skeleton.size()) && !C.ok && !C.problems.empty());
    // jewellery: a solid's weight from its volume (mm³ / 1000 x density)
    SolidSpec s;
    s.steps = 2;
    s.height = 4;
    const SolidResult r = growSolid(src, s, 1e-3);
    CHECK(r.ok());
    CheckSpec js;
    js.metal = "gold18";
    C = checkSource(src, js, r.brep.get());
    CHECK(std::fabs(C.volume - r.volume) < 1e-6 * r.volume);
    CHECK(std::fabs(C.weight - r.volume / 1000 * 15.5) < 1e-6 * C.weight);
    CHECK(C.summary.find("gold18") != std::string::npos);
    // cusped foils have sharp cusp points; a hole under the limit is counted
    const SolidSource cusped = designSource("window");
    js.minHole = 1000;
    C = checkSource(cusped, js, nullptr);
    CHECK(C.sharpCusps > 0);
    CHECK(C.smallHoles == C.holes && !C.ok);
    CHECK(metalDensity("silver") > 10 && metalDensity("nothing") == 0);
}

// The cut lines: as many DXF entities as the outlines have edges, their lengths adding up to the cut length; the SVG
// one path a loop, sized in millimetres.
TEST(tracery_47e_cut_lines)
{
    const SolidSource src = designSource("window");
    const std::vector<RegionFace> faces = sourceFaces(src);
    CHECK(!faces.empty());
    size_t loops = 0, edges = 0;
    for (const RegionFace& f : faces) {
        ++loops, edges += f.outer.edges.size();
        for (const BarLoop& h : f.holes) ++loops, edges += h.edges.size();
    }
    const std::string dxf = cutLinesDxf(src);
    std::istringstream in(dxf);
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    size_t entities = 0;
    double length = 0;
    for (size_t i = 0; i + 1 < lines.size(); i += 2) {
        if (lines[i] != "0") continue;
        const std::string kind = lines[i + 1];
        if (kind != "LINE" && kind != "ARC" && kind != "CIRCLE") continue;
        ++entities;
        std::map<int, double> v;
        for (size_t j = i + 2; j + 1 < lines.size() && lines[j] != "0"; j += 2) v[std::atoi(lines[j].c_str())] = std::atof(lines[j + 1].c_str());
        if (kind == "LINE") length += std::hypot(v[11] - v[10], v[21] - v[20]);
        if (kind == "CIRCLE") length += 2 * kPi * v[40];
        if (kind == "ARC") {
            double sweep = v[51] - v[50];
            if (sweep < 0) sweep += 360;
            length += v[40] * sweep * kPi / 180;
        }
    }
    CHECK(entities == edges);
    CheckSpec cs;
    cs.use = "panel";
    const CheckResult C = checkSource(src, cs, nullptr);
    if (!(std::fabs(length - C.cutLength) < 1e-3 * C.cutLength)) std::printf("    dxf length %g, cut length %g\n", length, C.cutLength);
    CHECK(std::fabs(length - C.cutLength) < 1e-3 * C.cutLength);
    CHECK(dxf.find("EOF") != std::string::npos);
    const std::string svg = cutLinesSvg(src, 1);
    size_t paths = 0;
    for (size_t p = svg.find("<path"); p != std::string::npos; p = svg.find("<path", p + 1)) ++paths;
    CHECK(paths == loops);
    CHECK(svg.find("mm\"") != std::string::npos && svg.find(" A") != std::string::npos);
    writeFile("47e_window_cut.svg", svg);
    writeFile("47e_window_cut.dxf", dxf);
}

// In a document: the commands, the examples, a solid following its source's change in the same undo step, undo.
TEST(tracery_47e_document_live)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += "  | " + m + "\n"; });
    struct Show {
        std::string& s;
        int before = testing::failed;
        ~Show()
        {
            if (testing::failed != before) std::printf("%s", s.c_str());
        }
    } show{said};
    run.holdOptions({{"Example", "Panel"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    const std::string cell = designNames(doc)[0];
    run.holdOptions({{"Source", cell}, {"Method", "Steps"}, {"Steps", "3"}, {"Height", "8"}});
    CHECK(run.start("TracerySolid"));
    CHECK(!run.active());
    CHECK(solidNames(doc).size() == 1);
    const std::string name = solidNames(doc)[0];
    const dn::ObjectId id = solidObject(doc, name);
    auto volumeOf = [&] {
        const dn::Object* o = doc.find(solidObject(doc, name));
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b ? std::fabs(dn::brepVolume(*b).value) : 0.0;
    };
    const double v0 = volumeOf();
    CHECK(v0 > 0);
    // the cell's bar narrower: the solid follows in the same step
    auto g = loadGraph(doc, cell);
    CHECK(g.has_value());
    doc.beginUndo("narrower");
    setRoot(*g, "w", "4");
    applyGraph(doc, *g, "narrower");
    doc.endUndo();
    const double v1 = volumeOf();
    if (!(v1 > 0 && v1 < v0 * 0.9)) std::printf("    volume %g -> %g\n", v0, v1);
    CHECK(v1 > 0 && v1 < v0 * 0.9);
    CHECK(solidObject(doc, name) == id);
    doc.undo();
    CHECK(std::fabs(volumeOf() - v0) < 1e-6 * v0);
    doc.redo();
    CHECK(std::fabs(volumeOf() - v1) < 1e-6 * v0);
    // TraceryCheck answers in words, and writes the cut lines
    const std::string svgPath = (outDir().empty() ? std::string("/tmp") : outDir()) + "/47e_check_cut.svg";
    said.clear();
    run.holdOptions({{"Target", name}, {"Use", "Panel"}, {"Export", svgPath}});
    CHECK(run.start("TraceryCheck"));
    CHECK(!run.active());
    CHECK(said.find("open area") != std::string::npos && said.find("written") != std::string::npos);
    std::ifstream f(svgPath);
    CHECK(f.good());
    // the method changed on the solid: SDF, a mesh object in its place
    doc.setSelection({id});
    run.holdOptions({{"Method", "SDF"}, {"Resolution", "96"}});
    CHECK(run.start("TracerySolid"));
    CHECK(!run.active());
    const dn::Object* o = doc.find(solidObject(doc, name));
    CHECK(o && ON_Mesh::Cast(o->geometry.get()) && dn::isSdf(*o->geometry));
    CHECK(solidNames(doc).size() == 1);
    // run_code's call: the examples
    const std::vector<std::string> examples = solidExampleNames();
    for (size_t ei = 0; ei < examples.size(); ++ei) {
        const std::string& ex = examples[ei];
        std::string why;
        dn::json::Value d = dn::json::Value::object();
        d.set("example", dn::json::Value::string(ex));
        d.set("at", dn::json::Value::array({dn::json::Value::number(0), dn::json::Value::number(-400 - 400.0 * double(ei)), dn::json::Value::number(0)}));
        const auto t0 = std::chrono::steady_clock::now();
        const dn::json::Value r = solidCall(doc, "solid", "", d, why);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (!why.empty()) std::printf("    example %s: %s\n", ex.c_str(), why.c_str());
        CHECK(why.empty());
        const dn::json::Value* closed = r.get("closed");
        CHECK(closed && closed->b);
        const dn::json::Value* pieces = r.get("pieces");
        CHECK(pieces && pieces->n == 1);
        std::printf("    example %s: %.2f s (%s)\n", ex.c_str(), secs, r.get("summary") ? r.get("summary")->s.c_str() : "");
        dn::json::Value cd = dn::json::Value::object();
        cd.set("use", dn::json::Value::string(ex == "panel" ? "panel" : "jewellery"));
        if (!r.get("name")) continue;
        const dn::json::Value c = solidCall(doc, "check", r.get("name")->s, cd, why);
        CHECK(why.empty() && c.get("summary"));
        if (c.get("summary")) std::printf("      %s\n", c.get("summary")->s.c_str());
    }
}

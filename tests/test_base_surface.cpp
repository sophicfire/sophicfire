// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE (docs/commands/base_surface.md): the Conform modifier (BASE-A), check base_surface (BASE-B), big-form handles
// and the whole-cage fit (BASE-C), the method guide (BASE-D).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/BaseSurface.h"
#include "core/CommandRunner.h"
#include "core/ToolsFiles.h"
#include "core/Conform.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/MeshPrimitives.h"
#include "core/ModelingGuide.h"
#include "core/PartStructure.h"
#include "core/ModelCheck.h"
#include "core/Modifiers.h"
#include "core/SubD.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::array<ON_3dPoint, 8> boxCorners(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
            P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
}

std::unique_ptr<ON_SubD> subdBox(const ON_3dPoint& lo, const ON_3dPoint& hi, int nx, int ny, int nz)
{
    const auto c = boxCorners(lo, hi);
    return std::unique_ptr<ON_SubD>(ON_SubD::CreateSubDBox(c.data(), ON_SubDEdgeTag::Smooth, unsigned(nx), unsigned(ny), unsigned(nz), nullptr));
}

// A flat grid of nx x ny quads at height z over [x0,x1] x [y0,y1].
ON_Mesh grid(double x0, double x1, double y0, double y1, double z, int nx, int ny)
{
    return *dn::meshPlane({P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z)}, nx, ny);
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    const dn::Object* obj(dn::ObjectId id) const { return doc.find(id); }
};

// How far each of the mesh's points (or a SubD's limit points, or a curve's samples) lies from the guide's surface,
// minus `offset`: the largest.
double worstOff(const ON_Geometry& g, const dn::ConformGuide& guide, double offset)
{
    std::vector<ON_3dPoint> pts;
    if (const auto* m = ON_Mesh::Cast(&g))
        for (int i = 0; i < m->VertexCount(); ++i) pts.push_back(ON_3dPoint(m->m_V[i]));
    else if (const auto* s = ON_SubD::Cast(&g)) {
        ON_SubDVertexIterator it(*s);
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) pts.push_back(v->SurfacePoint());
    } else if (const auto* c = ON_Curve::Cast(&g)) {
        for (int i = 0; i <= 40; ++i) pts.push_back(c->PointAt(c->Domain().ParameterAt(i / 40.0)));
    }
    double worst = 0;
    for (const auto& p : pts) worst = std::max(worst, std::abs(guide.tree->nearest(p).distance - std::abs(offset)));
    return worst;
}

}  // namespace

// BASE-A 1: a flat mesh patch above a smooth SubD box goes onto its top at the offset, and follows it when the box is
// made taller (each point to the same place on the changed guide, not re-projected from where it was).
TEST(base_a_conform_snap_and_follow)
{
    dn::initOpenNurbs();
    Session s;
    const auto guideId = s.doc.add(*subdBox(P(-10, -6, 0), P(10, 6, 6), 4, 3, 2));
    ON_Mesh patch = grid(-4, 4, -2, 2, 9, 8, 4);
    const auto detail = s.doc.add(patch);
    s.doc.select(detail);
    CHECK(s.line("ConformTo Guide=" + std::to_string(guideId) + " Offset=0.5"));
    std::printf("  %s", s.said.c_str());
    const dn::Object* d = s.obj(detail);
    CHECK(d && d->modifiers && d->modifiers->layers.size() == 1 && d->modifiers->layers[0].kind == dn::ModKind::Conform);
    const auto g0 = dn::conformGuideOf(s.obj(guideId)->geometry);
    CHECK(g0 != nullptr);
    if (!d || !g0) return;
    const double off0 = worstOff(*d->geometry, *g0, 0.5);
    std::printf("  on the guide: worst %.4g from offset 0.5, patch top %.3f, undo steps %zu\n", off0, d->geometry->BoundingBox().m_max.z, s.doc.undoCount());
    CHECK(off0 < 0.02);
    // The guide made taller (its points scaled about z = 0): the patch follows, still 0.5 above.
    ON_Xform up = ON_Xform::DiagonalTransformation(1, 1, 1.5);
    auto taller = std::unique_ptr<ON_Geometry>(s.obj(guideId)->geometry->Duplicate());
    taller->Transform(up);
    s.doc.beginUndo("taller");
    CHECK(s.doc.replace(guideId, *taller));
    s.doc.endUndo();
    const auto g1 = dn::conformGuideOf(s.obj(guideId)->geometry);
    d = s.obj(detail);
    CHECK(d && d->modifiers);
    const double off1 = worstOff(*d->geometry, *g1, 0.5);
    ON_BoundingBox b = d->geometry->BoundingBox();
    std::printf("  after the guide grew: worst %.4g, patch top z %.3f\n", off1, b.m_max.z);
    CHECK(off1 < 0.03);
    CHECK(b.m_min.z > 8.5);  // the box's top went from about 6 to about 9
    // Undo takes both back.
    CHECK(s.doc.undo());
    d = s.obj(detail);
    std::printf("  undo steps %zu\n", s.doc.undoCount());
    std::printf("  undone: guide top %.3f, patch top %.3f\n", s.obj(guideId)->geometry->BoundingBox().m_max.z, d->geometry->BoundingBox().m_max.z);
    CHECK(std::abs(d->geometry->BoundingBox().m_max.z - b.m_max.z) > 1);
}

// BASE-A 2: a detail moved stays on the guide (put on it again where it now is); its guide shape is not moved with it.
TEST(base_a_conform_detail_moved)
{
    dn::initOpenNurbs();
    Session s;
    const auto guideId = s.doc.add(*subdBox(P(-10, -6, 0), P(10, 6, 6), 4, 3, 2));
    const auto detail = s.doc.add(grid(-6, -2, -2, 2, 8, 4, 4));
    s.doc.select(detail);
    CHECK(s.line("ConformTo Guide=" + std::to_string(guideId) + " Offset=0.2"));
    s.doc.select(detail);
    CHECK(s.line("Move 0,0,0 8,0,3"));
    const auto g = dn::conformGuideOf(s.obj(guideId)->geometry);
    const dn::Object* d = s.obj(detail);
    CHECK(d && d->modifiers && g);
    if (!d || !g) return;
    const double off = worstOff(*d->geometry, *g, 0.2);
    const ON_BoundingBox b = d->geometry->BoundingBox();
    std::printf("  moved: centre x %.2f, worst %.4g from the offset\n", b.Center().x, off);
    CHECK(std::abs(b.Center().x - 4) < 0.5);
    CHECK(off < 0.03);
    // The kept guide shape is the guide's (not moved with the detail).
    const ON_BoundingBox gb = d->modifiers->layers[0].param("Shape")->geometry->BoundingBox();
    CHECK(std::abs(gb.m_min.x + 10) < 1.5);
}

// BASE-A 3: a curve and a SubD patch conform: the curve's samples and the SubD's limit points lie on a round guide.
TEST(base_a_conform_curve_and_subd)
{
    dn::initOpenNurbs();
    ON_Mesh ball = *dn::meshEllipsoid(ON_Plane::World_xy, 10, 10, 10, 48, 64);
    auto guide = std::make_shared<const ON_Mesh>(ball);
    const auto g = dn::conformGuideOf(guide);
    CHECK(g != nullptr);
    if (!g) return;
    dn::ConformSettings cs;
    std::string why;
    ON_LineCurve line(P(-6, -3, 12), P(6, 3, 12));
    auto c = dn::conformGeometry(line, *g, *g, cs, 0.001, why);
    CHECK(c != nullptr);
    if (c) {
        const double off = worstOff(*c, *g, 0);
        std::printf("  curve on the ball: worst %.4g\n", off);
        CHECK(off < 0.1);
    }
    auto patch = subdBox(P(-3, -3, 11), P(3, 3, 12), 3, 3, 1);
    cs.offset = 0.3;
    auto sd = dn::conformGeometry(*patch, *g, *g, cs, 0.001, why);
    CHECK(sd != nullptr && ON_SubD::Cast(sd.get()));
    if (sd) {
        // The bottom of the patch is on the ball; its limit points are within reach of the offset (a box: top and bottom
        // both go to the surface, so both at 0.3).
        const double off = worstOff(*sd, *g, 0.3);
        std::printf("  SubD on the ball: worst %.4g\n", off);
        CHECK(off < 0.05);
    }
    // Direction: dropped straight down onto the ball (x and y kept).
    cs.offset = 0;
    cs.alongDirection = true;
    cs.direction = -ON_3dVector::ZAxis;
    ON_LineCurve l2(P(-3, 1, 20), P(3, 1, 20));
    auto c2 = dn::conformGeometry(l2, *g, *g, cs, 0.001, why);
    CHECK(c2 != nullptr);
    if (c2) {
        const ON_3dPoint a = ON_Curve::Cast(c2.get())->PointAtStart();
        CHECK(std::abs(a.x + 3) < 0.05 && std::abs(a.y - 1) < 0.05 && a.z > 8.5);
    }
}

// BASE-A 4: saved and read back, the layer keeps its guide (by ID) and still follows it; EditModifiers changes the offset.
TEST(base_a_conform_file_and_edit)
{
    dn::initOpenNurbs();
    Session s;
    const auto guideId = s.doc.add(*subdBox(P(-10, -6, 0), P(10, 6, 6), 4, 3, 2));
    const auto detail = s.doc.add(grid(-3, 3, -2, 2, 9, 6, 4));
    s.doc.select(detail);
    CHECK(s.line("ConformTo Guide=" + std::to_string(guideId) + " Offset=0.5"));
    s.doc.select(detail);
    CHECK(s.line("EditModifiers Layer=Conform Offset=1.5"));
    const auto g = dn::conformGuideOf(s.obj(guideId)->geometry);
    CHECK(worstOff(*s.obj(detail)->geometry, *g, 1.5) < 0.03);
    const std::string path = (std::filesystem::temp_directory_path() / "dn_base_a_conform.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::Object* d = nullptr;
    const dn::Object* gd = nullptr;
    for (const auto& x : back.objects()) {
        if (x.uuid == s.obj(detail)->uuid) d = &x;
        if (x.uuid == s.obj(guideId)->uuid) gd = &x;
    }
    CHECK(d && d->modifiers && gd);
    if (!d || !gd) return;
    CHECK(d->modifiers->layers[0].kind == dn::ModKind::Conform && std::abs(d->modifiers->layers[0].number("Offset") - 1.5) < 1e-12);
    CHECK(d->modifiers->layers[0].param("Bound")->geometry != nullptr);
    // The guide changed in the read model: the detail follows.
    auto taller = std::unique_ptr<ON_Geometry>(gd->geometry->Duplicate());
    taller->Transform(ON_Xform::DiagonalTransformation(1, 1, 2));
    const dn::ObjectId gid = gd->id, did = d->id;
    back.beginUndo("taller");
    CHECK(back.replace(gid, *taller));
    back.endUndo();
    const auto g2 = dn::conformGuideOf(back.find(gid)->geometry);
    const double off = worstOff(*back.find(did)->geometry, *g2, 1.5);
    std::printf("  read back and the guide doubled in height: worst %.4g\n", off);
    CHECK(off < 0.05);
    std::filesystem::remove(path);
}

// ---------------------------------------------------------------- BASE-B: check base_surface

namespace {
std::vector<ON_3dPoint> points(const ON_SubD& s)
{
    std::vector<std::pair<unsigned, ON_3dPoint>> v;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* x = it.FirstVertex(); x; x = it.NextVertex()) v.push_back({x->m_id, x->ControlNetPoint()});
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<ON_3dPoint> out;
    for (auto& x : v) out.push_back(x.second);
    return out;
}
bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }
}  // namespace

// BASE-B 1: a clean whole box (symmetric, no openings, poles only at its corners) passes; the same box with its top
// made wavy shows wobbling structure lines with where; a mesh with a small hole shows the hole as a small opening.
TEST(base_b_check_clean_and_wavy)
{
    dn::initOpenNurbs();
    auto clean = subdBox(P(-30, -10, 0), P(30, 10, 15), 8, 3, 2);
    const dn::BaseSurfaceReport r = dn::analyzeBaseSurface(*clean, {});
    CHECK(r.ok);
    int mid = 0, wobbly = 0;
    for (const auto& p : r.poles) mid += p.corner ? 0 : 1;
    for (const auto& l : r.lines) wobbly += (l.bumps > 2 || l.wiggles > 2) ? 1 : 0;
    for (const auto& l : r.lines)
        if (l.bumps > 2 || l.wiggles > 2)
            std::printf("  wobbly: %zu edges closed %d bumps %d wiggles %d rough %.3g at (%.3g, %.3g, %.3g) ends %s/%s\n", l.edges.size(), int(l.closed), l.bumps,
                        l.wiggles, l.roughness, l.worstAt.x, l.worstAt.y, l.worstAt.z, l.startEnd.c_str(), l.endEnd.c_str());
    std::printf("  clean: %d points, %d faces, %zu openings, %zu poles (%d mid-panel), %zu lines (%d through, %d wobbly), mirror %d err %.3g\n",
                r.vertices, r.faces, r.openings.size(), r.poles.size(), mid, r.lines.size(), r.linesThrough, wobbly, r.mirrorAxis, r.mirrorError);
    CHECK(r.openings.empty());
    CHECK(mid == 0);
    CHECK(wobbly == 0);
    CHECK(r.mirrorAxis == 0 || r.mirrorAxis == 1);
    // Wavy: the top's points along x pushed up and down in turn.
    auto pts = points(*clean);
    for (auto& p : pts)
        if (p.z > 14.9 && std::abs(p.y) < 9) p.z += (int(std::lround((p.x + 30) / 7.5)) % 2 ? 2.5 : -2.5);
    auto wavy = dn::subdWithControlPoints(*clean, pts);
    CHECK(wavy != nullptr);
    if (!wavy) return;
    const dn::BaseSurfaceReport w = dn::analyzeBaseSurface(*wavy, {});
    int wob2 = 0;
    for (const auto& l : w.lines) wob2 += (l.bumps > 2 || l.wiggles > 2) ? 1 : 0;
    std::printf("  wavy: %d wobbly lines\n", wob2);
    CHECK(wob2 > 0);
    // Through check: the rows, as MCP reads them.
    dn::Document doc;
    const auto a = doc.add(*clean), b = doc.add(*wavy);
    dn::CheckRequest q;
    q.ids = {a, b};
    q.checks = {"base_surface"};
    q.baseSurface = dn::BaseSurfaceLimits{};
    const dn::Info out = dn::runChecks(doc, q);
    const std::string json = out.json();
    CHECK(has(json, "\"item\":\"fair_lines\"") || has(json, "\"item\": \"fair_lines\""));
    CHECK(has(json, "loops_through") && has(json, "budget") && has(json, "symmetry") && has(json, "poles") && has(json, "spacing") && has(json, "openings"));
    CHECK(out.get("pass") && !out.get("pass")->flag);  // the wavy one fails fair_lines
    // A small hole in a mesh cage: the opening is flagged small (it belongs in the detail layer).
    ON_Mesh m = dn::subdSurfaceMesh(*clean, 1);
    ON_Mesh holed;
    for (int i = 0; i < m.VertexCount(); ++i) holed.m_V.Append(m.m_V[i]);
    const int skip = m.FaceCount() / 2;
    for (int i = 0; i < m.FaceCount(); ++i)
        if (i != skip) holed.m_F.Append(m.m_F[i]);
    holed.Compact();
    dn::Document doc2;
    const auto h = doc2.add(holed);
    q.ids = {h};
    const std::string j2 = dn::runChecks(doc2, q).json();
    std::printf("  holed mesh: %s\n", j2.substr(0, 400).c_str());
    CHECK(has(j2, "small"));
}

// BASE-B 2: proportions and deviation against a reference: the box against itself passes, against a longer one fails.
TEST(base_b_check_against_reference)
{
    dn::initOpenNurbs();
    dn::Document doc;
    auto box = subdBox(P(-30, -10, 0), P(30, 10, 15), 6, 3, 2);
    const auto a = doc.add(*box);
    const auto same = doc.add(dn::subdSurfaceMesh(*box, 3));
    const auto longer = doc.add(dn::subdSurfaceMesh(*subdBox(P(-45, -10, 0), P(45, 10, 15), 6, 3, 2), 3));
    dn::CheckRequest q;
    q.ids = {a};
    q.checks = {"base_surface"};
    q.baseSurface = dn::BaseSurfaceLimits{};
    q.against = {same};
    const std::string j1 = dn::runChecks(doc, q).json();
    q.against = {longer};
    const std::string j2 = dn::runChecks(doc, q).json();
    const auto row = [](const std::string& j) {
        const size_t i = j.find("proportions");
        return i == std::string::npos ? std::string() : j.substr(i > 300 ? i - 300 : 0, 900);
    };
    std::printf("  same: %s\n  longer: %s\n", row(j1).c_str(), row(j2).c_str());
    CHECK(has(j1, "proportion_off_percent") && has(j1, "deviation_p95_percent"));
    CHECK(has(j2, "base_surface proportions object") && !has(j1, "base_surface proportions object"));
}

// ---------------------------------------------------------------- BASE-C: FormHandle and FitBase

TEST(base_c_form_handle)
{
    dn::initOpenNurbs();
    Session s;
    const auto id = s.doc.add(*subdBox(P(-30, -10, 0), P(30, 10, 15), 8, 3, 2));
    s.doc.select(id);
    auto box = [&]() {
        ON_BoundingBox b;
        for (const auto& p : points(*ON_SubD::Cast(s.obj(id)->geometry.get()))) b.Set(p, true);
        return b;
    };
    CHECK(s.line("FormHandle Length=90 Height=20"));
    std::printf("  %s", s.said.c_str());
    ON_BoundingBox b = box();
    CHECK(std::abs((b.m_max.x - b.m_min.x) - 90) < 1e-6);
    CHECK(std::abs((b.m_max.z - b.m_min.z) - 20) < 1e-6 && std::abs(b.m_min.z) < 1e-9);  // about the ground
    CHECK(std::abs(b.m_max.y - 10) < 1e-6);                                              // the width kept
    // A section raised: points near x = 30 go up, the far end does not.
    CHECK(s.line("FormHandle At=30 Falloff=20 Move=0,0,5"));
    b = box();
    CHECK(b.m_max.z > 24);
    double atStart = -1e9;
    for (const auto& p : points(*ON_SubD::Cast(s.obj(id)->geometry.get())))
        if (p.x < -40) atStart = std::max(atStart, p.z);
    CHECK(std::abs(atStart - 20) < 1e-6);
    // Taper and twist run; a named set moves with its ring.
    CHECK(s.line("FormHandle Taper=0.7 Twist=10"));
    const bool saved = s.line("FormHandle Save=nose Vertices=1,2,3");
    std::printf("  %s", s.said.c_str());
    CHECK(saved);
    CHECK(has(s.said, "nose"));
    const auto before = points(*ON_SubD::Cast(s.obj(id)->geometry.get()));
    CHECK(s.line("FormHandle Name=nose Move=0,0,3 Rings=1"));
    const auto after = points(*ON_SubD::Cast(s.obj(id)->geometry.get()));
    int moved = 0;
    for (size_t i = 0; i < before.size(); ++i) moved += before[i].DistanceTo(after[i]) > 1e-9 ? 1 : 0;
    std::printf("  named set: %d points moved (3 named, one ring)\n", moved);
    CHECK(moved > 3 && moved < int(before.size()));
    // Undo goes back one step.
    CHECK(s.doc.undo());
    const auto back = points(*ON_SubD::Cast(s.obj(id)->geometry.get()));
    CHECK(back[0].DistanceTo(before[0]) < 1e-9);
    CHECK(!s.line("FormHandle Name=unknown Move=0,0,1"));
}

TEST(base_c_fit_base)
{
    dn::initOpenNurbs();
    Session s;
    // A lean box cage and an elongated, lower ellipsoid as the reference.
    const auto id = s.doc.add(*subdBox(P(-10, -10, 0), P(10, 10, 20), 4, 4, 3));
    ON_Plane pl = ON_Plane::World_xy;
    auto ell = dn::meshEllipsoid(pl, 25, 9, 7, 48, 64);
    const auto ref = s.doc.add(*ell);
    s.doc.select(id);
    CHECK(s.line("FitBase Target=" + std::to_string(ref) + " Iterations=25"));
    std::printf("  %s", s.said.c_str());
    CHECK(has(s.said, "->"));
    // the numbers in the answer: before and after p95
    const auto tree = dn::conformGuideOf(s.obj(ref)->geometry);
    CHECK(tree != nullptr);
    if (!tree) return;
    double worst = 0;
    const auto* sd = ON_SubD::Cast(s.obj(id)->geometry.get());
    ON_SubDVertexIterator it(*sd);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) worst = std::max(worst, tree->tree->nearest(v->SurfacePoint()).distance);
    std::printf("  worst limit point off the ellipsoid after: %.3g (of a 50 long body)\n", worst);
    CHECK(worst < 2.5);
    // its topology kept
    CHECK(int(sd->VertexCount()) == int(points(*subdBox(P(-10, -10, 0), P(10, 10, 20), 4, 4, 3)).size()));
}

// ---------------------------------------------------------------- BASE-D: the method

TEST(base_d_guide_topic_and_strategy)
{
    const auto* t = dn::findGuideTopic("base_surface");
    CHECK(t != nullptr);
    if (!t) return;
    const std::string text = dn::guideTopicText(*t);
    size_t at = 0;
    for (const char* w : {"section table FIRST", "SectionCage Axis=X", "Reading the stations", "Iterating on marked lines", "FormHandle", "FitBase", "through-running", "check checks=[\"base_surface\"]", "ConformTo", "BuildingFromMass", "Do not"}) {
        const size_t i = text.find(w, at);
        if (i == std::string::npos) std::printf("  no '%s' after %zu\n", w, at);
        CHECK(i != std::string::npos);
        if (i != std::string::npos) at = i;
    }
    // linked from fit_to_reference and curved_buildings
    for (const char* other : {"fit_to_reference", "curved_buildings"}) {
        const auto* o = dn::findGuideTopic(other);
        CHECK(o && dn::guideTopicText(*o).find("topic=base_surface") != std::string::npos);
    }
    // plan's structure: a curved building planned another way gets the hint; as base surface + detail layer it does not.
    // Card CAGE: a car planned another way gets the section-table hint (SectionCage); planned as a section cage it does
    // not. A chair does not.
    dn::PartStructure bld;
    bld.kind = "flowing office building";
    bld.strategy.given = true;
    bld.strategy.approach = "solid cutting";
    CHECK(!dn::baseSurfaceHint(bld).empty());
    bld.strategy.approach = "base surface + detail layer";
    CHECK(dn::baseSurfaceHint(bld).empty());
    dn::PartStructure car;
    car.kind = "sports car";
    car.strategy.given = true;
    car.strategy.approach = "SubD box modeling";
    CHECK(dn::baseSurfaceHint(car).find("SectionCage") != std::string::npos);
    car.strategy.approach = "base surface + detail layer (section cage)";
    CHECK(dn::baseSurfaceHint(car).empty());
    car.strategy.approach = "base surface + detail layer";
    car.strategy.steps = {"SectionCage from a 8 x 9 table", "FitBase"};
    CHECK(dn::baseSurfaceHint(car).empty());
    dn::PartStructure chair;
    chair.kind = "armchair";
    CHECK(dn::baseSurfaceHint(chair).empty());
}

// BASE-E finding: Height=Relief lays a pad far from the guide onto it, keeping its own thickness.
TEST(base_a_conform_relief)
{
    dn::initOpenNurbs();
    Session s;
    const auto guideId = s.doc.add(*subdBox(P(-10, -6, 0), P(10, 6, 6), 4, 3, 2));
    const auto pad = s.doc.add(*subdBox(P(-2, -2, 20), P(2, 2, 21), 2, 2, 1));
    const double thick0 = s.obj(pad)->geometry->BoundingBox().Diagonal().z;
    s.doc.select(pad);
    CHECK(s.line("ConformTo Guide=" + std::to_string(guideId) + " Height=Relief Offset=0.2"));
    const ON_BoundingBox b = s.obj(pad)->geometry->BoundingBox();
    std::printf("  pad: z %.3f .. %.3f (was %.3f thick)\n", b.m_min.z, b.m_max.z, thick0);
    CHECK(b.m_min.z > 5.5 && b.m_min.z < 6.6);                // on the box's top
    CHECK(std::abs((b.m_max.z - b.m_min.z) - thick0) < 0.25);  // its thickness kept
}

namespace {

// How often a curve's curvature turns from one side to the other about `axis` (the signed curvature (T x K) . axis
// along its length; values under a tenth of the largest, or bending less than a radius of 20 times its length, left out
// as straight): its wobbles. `largest`: the largest such curvature.
int wobbles(const ON_Curve& c, const ON_3dVector& axis, double* largest = nullptr, int n = 600)
{
    std::vector<double> k;
    const double L = dn::arcLength(c, c.Domain().Min(), c.Domain().Max());
    std::vector<double> at(size_t(n) + 1);
    for (int i = 0; i <= n; ++i) at[size_t(i)] = L * i / n;
    const std::vector<double> t = dn::parametersAtLengths(c, at);
    double most = 0;
    for (int i = 0; i <= n; ++i) {
        ON_3dPoint p;
        ON_3dVector d1, d2, T, K;
        if (!c.Ev2Der(t[size_t(i)], p, d1, d2) || !ON_EvCurvature(d1, d2, T, K)) continue;
        const double v = ON_CrossProduct(T, K) * axis;
        k.push_back(v);
        most = std::max(most, std::abs(v));
    }
    int changes = 0, last = 0;
    for (double v : k) {
        if (std::abs(v) < std::max(0.1 * most, 0.05 / std::max(L, 1e-9))) continue;
        const int sg = v > 0 ? 1 : -1;
        if (last && sg != last) ++changes;
        last = sg;
    }
    if (largest) *largest = most;
    return changes;
}

}  // namespace

// BASE fix round: a curve conformed onto a smooth SubD guide is as fair as it was: no more wobbles than the input
// (no staircase from samples landing on different triangles), few control points, its degree kept, on the guide.
TEST(base_a_conform_curve_fair)
{
    dn::initOpenNurbs();
    // a box twisted 60 degrees up its height, so nearest points jump between faces
    auto box = subdBox(P(-3, -3, 0), P(3, 3, 24), 3, 3, 8);
    std::vector<ON_3dPoint> cp = dn::subdControlPoints(*box);
    for (auto& q : cp) {
        const double a = q.z / 24 * ON_PI / 3, x = q.x, y = q.y;
        q.x = x * std::cos(a) - y * std::sin(a), q.y = x * std::sin(a) + y * std::cos(a);
    }
    std::shared_ptr<const ON_Geometry> col(dn::subdWithControlPoints(*box, cp).release());
    const auto g = dn::conformGuideOf(col);
    CHECK(g != nullptr);
    if (!g) return;
    std::string why;
    struct Case {
        const char* what;
        std::unique_ptr<ON_Curve> in;
        ON_3dVector axis;
        bool direction;
        ON_3dVector dir;
    };
    std::vector<Case> cases;
    // rings around the column (nearest: a far ring lands on all four sides)
    for (double r : {5.2, 9.0})
        for (double z : {6.0, 13.0, 19.0}) {
            ON_Circle circle(ON_Plane(P(0, 0, z), ON_3dVector::ZAxis), r);
            cases.push_back({"ring", std::make_unique<ON_ArcCurve>(circle), ON_3dVector::ZAxis, false, {}});
        }
    // a cubic over the side, dropped along +y onto it (a rib from in front)
    {
        ON_3dPoint pts[5] = {P(-2.5, -9, 2), P(-1, -9, 8), P(1.5, -9, 12), P(-0.5, -9, 17), P(2, -9, 22)};
        auto nc = std::make_unique<ON_NurbsCurve>();
        nc->CreateClampedUniformNurbs(3, 4, 5, pts);
        cases.push_back({"rib", std::move(nc), ON_3dVector::YAxis, true, ON_3dVector::YAxis});
    }
    // a helix round the column, outside it (the sculpture's ribs)
    {
        std::vector<ON_3dPoint> hp;
        for (int i = 0; i < 25; ++i) {
            const double t = i / 24.0, a = 1.2 * t + 0.3;
            hp.push_back(P(5.5 * std::cos(a), 5.5 * std::sin(a), 1 + 22 * t));
        }
        auto nc = std::make_unique<ON_NurbsCurve>();
        nc->CreateClampedUniformNurbs(3, 4, int(hp.size()), hp.data());
        cases.push_back({"helix", std::move(nc), ON_3dVector::ZAxis, false, {}});
    }
    // a straight line up the front, dropped along +y (it should take the twisted face's curve: no wiggle)
    cases.push_back({"line", std::make_unique<ON_LineCurve>(P(0.5, -9, 1), P(0.5, -9, 23)), ON_3dVector::YAxis, true, ON_3dVector::YAxis});
    for (auto& c : cases) {
        dn::ConformSettings cs;
        cs.offset = 0.05;
        cs.alongDirection = c.direction;
        if (c.direction) cs.direction = c.dir;
        auto out = dn::conformGeometry(*c.in, *g, *g, cs, 0.001, why);
        CHECK(out != nullptr);
        const auto* oc = out ? ON_Curve::Cast(out.get()) : nullptr;
        CHECK(oc != nullptr);
        if (!oc) continue;
        ON_NurbsCurve on;
        oc->GetNurbForm(on);
        double k0 = 0, k1 = 0;
        const int w0 = wobbles(*c.in, c.axis, &k0), w1 = wobbles(*oc, c.axis, &k1);
        const double off = worstOff(*oc, *g, 0.05);
        std::printf("  %s: wobbles %d -> %d (largest curvature %.3g -> %.3g), %d points, degree %d, off the guide %.3g\n", c.what, w0, w1, k0, k1,
                    on.CVCount(), on.Degree(), off);
        CHECK(w1 <= w0);
        CHECK(on.CVCount() <= 48);
        CHECK(on.Degree() == std::max(3, c.in->Degree()) || on.Degree() == c.in->Degree());
        CHECK(off < 0.15);
        CHECK(oc->IsClosed() == c.in->IsClosed());
    }
}

// BASE fix round: Height=Relief binds the detail by its centre along the guide's normal there, so a pad standing off a
// twisted column lands whole on the side its centre faces: its back on the guide, its own thickness kept, nothing
// inside the column or left floating (each point to its own nearest tore pads across faces and left some in the air).
TEST(base_a_conform_relief_one_side)
{
    dn::initOpenNurbs();
    auto box = subdBox(P(-3, -3, 0), P(3, 3, 24), 3, 3, 8);
    std::vector<ON_3dPoint> cp = dn::subdControlPoints(*box);
    for (auto& q : cp) {
        const double a = q.z / 24 * ON_PI / 3, x = q.x, y = q.y;
        q.x = x * std::cos(a) - y * std::sin(a), q.y = x * std::sin(a) + y * std::cos(a);
    }
    std::shared_ptr<const ON_Geometry> col(dn::subdWithControlPoints(*box, cp).release());
    const auto g = dn::conformGuideOf(col);
    CHECK(g != nullptr);
    if (!g) return;
    int bad = 0;
    for (double ang : {0.0, 30.0, 45.0, 60.0, 90.0, 135.0, 200.0, 290.0}) {
        // a pad 0.3 thick (radially), 2 x 2 across, 7 out from the axis
        auto pad = subdBox(P(6.85, -1, 11), P(7.15, 1, 13), 2, 2, 1);
        ON_Xform rot;
        rot.Rotation(ang * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        pad->Transform(rot);
        dn::ConformSettings cs;
        cs.relief = true;
        cs.offset = 0.1;
        std::string why;
        auto out = dn::conformGeometry(*pad, *g, *g, cs, 0.001, why);
        CHECK(out != nullptr);
        if (!out) continue;
        const double d0 = pad->BoundingBox().Diagonal().Length(), d1 = out->BoundingBox().Diagonal().Length();
        double lowest = 1e300, highest = 0;
        int inside = 0;
        ON_SubDVertexIterator it(*ON_SubD::Cast(out.get()));
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) {
            const ON_3dPoint p = v->SurfacePoint();
            const auto n = g->tree->nearest(p);
            const auto& T = g->triangles[size_t(n.triangle)];
            ON_3dVector nn = g->normals[size_t(T[0])] + g->normals[size_t(T[1])] + g->normals[size_t(T[2])];
            nn.Unitize();
            if ((p - n.point) * nn < -0.05) ++inside;
            lowest = std::min(lowest, n.distance);
            highest = std::max(highest, n.distance);
        }
        std::printf("  pad at %g deg: size %.2f -> %.2f, %d inside, from the guide %.3f .. %.3f\n", ang, d0, d1, inside, lowest, highest);
        // the limit points of a 0.3 slab: its back at the offset, its front within its thickness (plus the guide's bend)
        if (inside > 0 || lowest > 0.25 || highest > 0.75 || d1 > 1.6 * d0) ++bad;
    }
    CHECK(bad == 0);
}

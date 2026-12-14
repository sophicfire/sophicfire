// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 32A (docs/commands/ai_native_features.md): what the second real score found. check's walls at open rims, a
// closed SubD's volume, the checks that fit curves and open surfaces; Booleans of coaxial parts (own kernel: coplanar
// faces merged), mesh splits on a ring of vertices and mesh fills welded; stair summaries said once.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshBoolean.h"
#include "core/MeshHoles.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

constexpr double kTol = 0.001;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> cylinder(double r, double z0, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, z0), ON_3dVector::ZAxis), r)), ON_3dVector(0, 0, h), true, kTol, why);
}
std::unique_ptr<ON_Brep> sphere(double r)
{
    const ON_ArcCurve hc(ON_Arc(P(0, 0, -r), P(r, 0, 0), P(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, kTol, why);
}
std::unique_ptr<ON_Brep> minus(const ON_Brep& a, const ON_Brep& b)
{
    dn::BooleanResult r = dn::booleanSolids(a, b, dn::BooleanOp::Difference, kTol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}
const dn::Info* result(const dn::Info& r, const std::string& check)
{
    const dn::Info* list = r.get("results");
    if (!list) return nullptr;
    for (const auto& row : list->list)
        if (row.get("check") && row.get("check")->text == check) return &row;
    return nullptr;
}
double num(const dn::Info* row, const char* key) { return row && row->get(key) ? row->get(key)->number : std::nan(""); }
bool passed(const dn::Info& r) { return r.get("pass") && r.get("pass")->flag; }

double smallestFaceArea(const ON_Mesh& m)
{
    double least = 1e300;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dPoint a = m.Vertex(f.vi[0]), b = m.Vertex(f.vi[1]), c = m.Vertex(f.vi[2]);
        least = std::min(least, 0.5 * ON_CrossProduct(b - a, c - a).Length());
    }
    return least;
}
void describeSlivers(const ON_Mesh& m)
{
    int shown = 0, open = 0;
    for (int i = 0; i < m.FaceCount() && shown < 4; ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dPoint a = m.Vertex(f.vi[0]), b = m.Vertex(f.vi[1]), c = m.Vertex(f.vi[2]);
        if (0.5 * ON_CrossProduct(b - a, c - a).Length() > 1e-9) continue;
        ++shown;
        std::printf("      sliver %d: vi %d %d %d sides %g %g %g at %g %g %g\n", i, f.vi[0], f.vi[1], f.vi[2], a.DistanceTo(b), b.DistanceTo(c),
                    c.DistanceTo(a), a.x, a.y, a.z);
    }
    const ON_MeshTopology& t = m.Topology();
    for (int e = 0; e < t.m_tope.Count(); ++e)
        if (t.m_tope[e].m_topf_count != 2) {
            ++open;
            const ON_3dPoint a = t.TopVertexPoint(t.m_tope[e].m_topvi[0]), b = t.TopVertexPoint(t.m_tope[e].m_topvi[1]);
            std::printf("      open edge (%d faces) %g %g %g -> %g %g %g\n", t.m_tope[e].m_topf_count, a.x, a.y, a.z, b.x, b.y, b.z);
        }
    std::printf("      edges not used twice: %d\n", open);
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    int saidCount(const std::string& part) const
    {
        return int(std::count_if(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; }));
    }
};

}  // namespace

// Row 1: a bowl (a sphere of 50 less one of 47, cut flat at z 0): its wall is 3 everywhere; the rim's edge gave 0.003.
TEST(b32_check_wall_bowl_rim)
{
    // Its section turned round the axis: the outer quarter circle down to the bottom, up the axis 3, the inner one back.
    ON_PolyCurve section;
    section.Append(new ON_ArcCurve(ON_Arc(P(50, 0, 0), P(50 * std::sqrt(0.5), 0, -50 * std::sqrt(0.5)), P(0, 0, -50))));
    section.Append(new ON_LineCurve(P(0, 0, -50), P(0, 0, -47)));
    section.Append(new ON_ArcCurve(ON_Arc(P(0, 0, -47), P(47 * std::sqrt(0.5), 0, -47 * std::sqrt(0.5)), P(47, 0, 0))));
    section.Append(new ON_LineCurve(P(47, 0, 0), P(50, 0, 0)));
    std::string why;
    auto bowl = dn::revolveCurve(section, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, kTol, why);
    CHECK(bowl && bowl->IsSolid());
    if (!bowl) return;
    dn::Document doc;
    const auto id = doc.add(*bowl);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"wall"};
    q.minWall = 2.9;
    const dn::Info r = dn::runChecks(doc, q);
    const double thin = num(result(r, "wall"), "thinnest");
    std::printf("    bowl: thinnest %g\n", thin);
    CHECK(thin > 2.9 && thin < 3.2);
    CHECK(passed(r));
}

// The enclosure's base: a box with walls and a floor 2 thick, open at the top; its rim's inner edge gave 1.17 and 0.33.
TEST(b32_check_wall_open_box_rim)
{
    auto base = minus(*box(0, 0, 0, 96, 60, 30), *box(2, 2, 2, 94, 58, 40));
    CHECK(base != nullptr);
    if (!base) return;
    dn::Document doc;
    const auto id = doc.add(*base);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"wall"};
    q.minWall = 2;
    const dn::Info r = dn::runChecks(doc, q);
    const double thin = num(result(r, "wall"), "thinnest");
    std::printf("    open box: thinnest %g\n", thin);
    CHECK(std::abs(thin - 2) < 0.02);
    CHECK(passed(r));
}

// Row 2: a closed SubD has a volume and an area (measured on its smooth surface), so the default checks pass.
TEST(b32_check_closed_subd)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
    const dn::Object& o = s.doc.objects().back();
    const dn::Info d = dn::objectDetails(s.doc, o);
    const double v = d.get("volume") ? d.get("volume")->number : 0, a = d.get("area") ? d.get("area")->number : 0;
    std::printf("    subd box: volume %g area %g\n", v, a);
    CHECK(v > 300 && v < 1000);  // rounded inside its 10 x 10 x 10 net
    CHECK(a > 200 && a < 600);
    dn::CheckRequest q;
    q.ids = {o.id};
    const dn::Info r = dn::runChecks(s.doc, q);
    CHECK(passed(r));
    CHECK(std::abs(num(result(r, "volume"), "volume") - v) < 1e-6);
}

// The whole model checked with no checks named: a curve and an open surface are not judged closed or for a volume.
TEST(b32_check_whole_model_fits_kinds)
{
    dn::Document doc;
    doc.add(*box(0, 0, 0, 10, 10, 10));
    ON_Polyline pl;
    for (const auto& p : {P(0, 20), P(10, 20), P(10, 30)}) pl.Append(p);
    doc.add(ON_PolylineCurve(pl));
    ON_Polyline outline;
    for (const auto& p : {P(0, 40), P(10, 40), P(10, 50), P(0, 50), P(0, 40)}) outline.Append(p);
    std::unique_ptr<ON_Brep> plane(ON_BrepTrimmedPlane(ON_Plane(P(0, 40), ON_3dVector::ZAxis), ON_PolylineCurve(outline)));
    if (plane) doc.add(*plane);
    const dn::Info r = dn::runChecks(doc, dn::CheckRequest{});
    CHECK(passed(r));
    const dn::Info* skipped = r.get("not_checked");
    CHECK(skipped && skipped->list.size() == (plane ? 2u : 1u));
    // Given by id, the open surface is still checked as a solid would be.
    if (plane) {
        dn::CheckRequest q;
        q.ids = {doc.objects().back().id};
        CHECK(!passed(dn::runChecks(doc, q)));
    }
}

// Two coaxial cylinders on one base united: the base is one face (DNURBS's own Boolean merges faces left in one plane).
TEST(b32_union_coaxial_merges_base)
{
    dn::BooleanResult r = dn::booleanSolids(*cylinder(20, 0, 5), *cylinder(12, 0, 30), dn::BooleanOp::Union, kTol);
    CHECK(r.error.empty() && r.breps.size() == 1);
    if (r.breps.size() != 1) return;
    const ON_Brep& b = *r.breps[0];
    CHECK(b.IsSolid());
    int atBase = 0;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BoundingBox fb = b.m_F[i].BoundingBox();
        if (fb.m_max.z < 1e-6) ++atBase;
    }
    std::printf("    faces %d, at the base %d\n", b.m_F.Count(), atBase);
    CHECK(atBase == 1);
}

// A sphere mesh split by a box whose bottom runs exactly along its equator's vertices: two closed halves, no face
// without area.
TEST(b32_mesh_split_on_vertex_ring)
{
    Session s;
    CHECK(s.line("MeshSphere VerticalFaces=16 AroundFaces=32 0,0,0 20"));
    const dn::ObjectId sphereId = s.doc.objects().back().id;
    CHECK(s.line("MeshBox -30,-30,0 30,30,0 30"));
    const ON_Mesh* sm = ON_Mesh::Cast(s.doc.find(sphereId)->geometry.get());
    const ON_Mesh* cm = ON_Mesh::Cast(s.doc.objects().back().geometry.get());
    CHECK(sm && cm);
    if (!sm || !cm) return;
    const dn::MeshBooleanResult r = dn::meshSplit(*sm, *cm);
    CHECK(r.meshes.size() == 2);
    for (const auto& m : r.meshes) {
        std::printf("    half: %d faces, closed %d, smallest face %g\n", m.FaceCount(), int(m.IsClosed()), smallestFaceArea(m));
        if (!m.IsClosed() || smallestFaceArea(m) <= 1e-6) describeSlivers(m);
        CHECK(m.IsClosed());
        CHECK(smallestFaceArea(m) > 1e-6);
    }
    // A difference along the same ring leaves no face without area either.
    const dn::MeshBooleanResult d = dn::meshBoolean(*sm, *cm, dn::MeshBoolOp::Difference);
    CHECK(d.meshes.size() == 1 && d.meshes[0].IsClosed() && smallestFaceArea(d.meshes[0]) > 1e-6);
}

// FillMeshHoles: the fill shares the rim's vertices (a box open at the top keeps its 8 vertices).
TEST(b32_fill_mesh_hole_welded)
{
    ON_Mesh m;
    const ON_3dPoint c[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    for (const auto& p : c) m.SetVertex(m.VertexCount(), p);
    m.SetQuad(m.FaceCount(), 0, 3, 2, 1);  // bottom, facing down
    m.SetQuad(m.FaceCount(), 0, 1, 5, 4);
    m.SetQuad(m.FaceCount(), 1, 2, 6, 5);
    m.SetQuad(m.FaceCount(), 2, 3, 7, 6);
    m.SetQuad(m.FaceCount(), 3, 0, 4, 7);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    CHECK(!m.IsClosed());
    const dn::FillHolesResult r = dn::fillMeshHoles(m, true);
    CHECK(r.filled == 1);
    CHECK(m.VertexCount() == 8);
    CHECK(m.IsClosed());
}

// Stairs say their summary once (when Enter makes them); rails standing above the rise are said.
TEST(b32_stair_summary_once)
{
    Session s;
    CHECK(s.line("SketchStairU Rails=Yes Riser=166.666667 Risers1=9 Risers2=9 0,0,0 0,1000,0 Enter"));
    CHECK(s.saidCount("18 risers, rise 3000") == 2);  // the preview's line and the summary
    CHECK(s.saidCount("Preview: 18 risers") == 1);
    CHECK(s.saidCount("Rails 900") >= 1);
}

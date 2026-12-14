// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 29B (docs/commands/mcp_ai_round3.md): SubDMirrorCopy (and the other SubD and mesh commands that run at once on a
// selection) use the options typed with their name, JoinCopy joins meshes, CageEdit's cage has its own kind name,
// ShrinkWrap's default edge length, the MeshRepair command, and Axis=X|Y|Z on Cylinder, Cone, TruncatedCone and Tube.
//
// Options are remembered for the whole run, so each test puts back the ones it changed.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/Cage.h"
#include "core/CommandGuides.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/ObjectInfo.h"
#include "core/ShrinkWrap.h"
#include "core/ToolsFiles.h"
#include "core/ViewImages.h"
#include "testing.h"

namespace {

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
    // One line played as run_command plays it; true when it ran to its end.
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        if (std::getenv("DN_DEBUG_B29"))
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    const dn::Object& last() const { return doc.objects().back(); }
    void selectAll()
    {
        doc.clearSelection();
        for (const auto& o : doc.objects()) doc.select(o.id);
    }
    void selectOnly(dn::ObjectId id)
    {
        doc.clearSelection();
        doc.select(id);
    }
};

ON_BoundingBox boxOf(const dn::Object& o) { return o.geometry->BoundingBox(); }

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

// The box's size along x, y, z.
bool sized(const ON_BoundingBox& b, double x, double y, double z, double tol = 1e-6)
{
    return near(b.m_max.x - b.m_min.x, x, tol) && near(b.m_max.y - b.m_min.y, y, tol) && near(b.m_max.z - b.m_min.z, z, tol);
}

}  // namespace

// Row 5: SubDMirrorCopy Axis=Y with a SubD already selected mirrors across the XZ plane.
TEST(b29_subd_mirror_copy_options_with_selection)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 5,0,0 15,10,0 10"));
    const dn::ObjectId box = s.last().id;
    s.selectOnly(box);
    CHECK(s.line("SubDMirrorCopy Axis=Y"));
    CHECK(!s.saidSomething("not used"));
    CHECK(s.doc.objects().size() == 2);
    const ON_BoundingBox b = boxOf(s.last());
    std::printf("  mirror Axis=Y: x %.3f..%.3f y %.3f..%.3f\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y);
    CHECK(near(b.m_min.y, -10, 1e-3) && near(b.m_max.y, 0, 1e-3));
    CHECK(near(b.m_min.x, 5, 1e-3) && near(b.m_max.x, 15, 1e-3));
    // Remembered once a copy is made: without options it is Y again; Axis=X puts it back.
    s.selectOnly(box);
    CHECK(s.line("SubDMirrorCopy"));
    CHECK(near(boxOf(s.last()).m_min.y, -10, 1e-3));
    s.selectOnly(box);
    CHECK(s.line("SubDMirrorCopy Axis=X"));
    const ON_BoundingBox bx = boxOf(s.last());
    CHECK(near(bx.m_min.x, -15, 1e-3) && near(bx.m_max.x, -5, 1e-3) && near(bx.m_min.y, 0, 1e-3));
}

// Row 6: JoinCopy with two meshes selected makes one joined mesh and keeps both.
TEST(b29_join_copy_meshes)
{
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
    const dn::ObjectId a = s.last().id;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 20,0,0 30,10,0 10"));
    const dn::ObjectId b = s.last().id;
    s.selectAll();
    CHECK(s.line("JoinCopy"));
    CHECK(s.doc.objects().size() == 3);
    CHECK(s.doc.find(a) && s.doc.find(b));
    const auto* m = ON_Mesh::Cast(s.last().geometry.get());
    CHECK(m && m->FaceCount() == 12);
    CHECK(m && sized(m->BoundingBox(), 30, 10, 10));
    CHECK(s.doc.selected().size() == 1 && s.doc.selected().front() == s.last().id);
    // Join still replaces them.
    s.selectOnly(a);
    s.doc.select(b);
    CHECK(s.line("Join"));
    CHECK(s.doc.objects().size() == 2 && !s.doc.find(a) && !s.doc.find(b));
}

// CageEdit's cage: "cage" in run_command answers and guides, "Cage" in get_object.
TEST(b29_cage_kind_name)
{
    Session s;
    CHECK(s.line("Sphere 0,0,0 5"));
    s.selectAll();
    s.line("CageEdit");
    if (s.run.active()) s.run.input(dn::Input::enter());
    if (s.run.active()) s.run.input(dn::Input::enter());
    const dn::Object* cage = nullptr;
    for (const auto& o : s.doc.objects())
        if (dn::isCage(*o.geometry)) cage = &o;
    CHECK(cage != nullptr);
    if (!cage) return;
    CHECK(dn::guideKindOf(*cage->geometry) == "cage");
    const dn::Info info = dn::objectDetails(s.doc, *cage);
    const dn::Info* kind = info.get("kind");
    CHECK(kind && kind->text == "Cage");
}

// Row 8: a default ShrinkWrap of a 10 box is a few thousand faces, not tens of thousands; TargetEdgeLength= still wins.
TEST(b29_shrink_wrap_default_edge)
{
    ON_BoundingBox box(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 10));
    CHECK(near(dn::shrinkWrapDefaultEdge(box), box.Diagonal().Length() / 40));
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
    s.selectAll();
    s.line("ShrinkWrap");  // waits for Enter
    if (s.run.active()) s.run.input(dn::Input::enter());
    const auto* w = ON_Mesh::Cast(s.last().geometry.get());
    CHECK(w && w->IsClosed());
    std::printf("  default wrap of a 10 box: %d faces\n", w ? w->FaceCount() : 0);
    CHECK(w && w->FaceCount() >= 1000 && w->FaceCount() <= 10000);
    const dn::ObjectId first = s.last().id;
    s.selectOnly(s.doc.objects().front().id);
    s.line("ShrinkWrap TargetEdgeLength=2");
    CHECK(s.run.active() && s.run.promptLine().find("TargetEdgeLength=2") != std::string::npos);
    if (s.run.active()) s.run.input(dn::Input::enter());
    const auto* w1 = ON_Mesh::Cast(s.last().geometry.get());
    CHECK(s.last().id != first && w1 && w1->FaceCount() > 0 && w1->FaceCount() < w->FaceCount());
    // A typed length is remembered for the rest of the run (there is no way back to the size-based one but a new run of
    // DNURBS); 2 is light for the other tests' wraps.
}

// MeshRepair: a command now; it reports each problem with the command that mends it.
TEST(b29_mesh_repair_command)
{
    CHECK(dn::createCommand("MeshRepair") != nullptr);
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
    s.selectAll();
    CHECK(s.line("MeshRepair"));
    CHECK(s.saidSomething("no problems found"));
    CHECK(s.line("MeshPlane XFaces=2 YFaces=2 20,0,0 30,10,0"));
    s.selectOnly(s.last().id);
    CHECK(s.line("MeshRepair"));
    CHECK(s.saidSomething("naked edges") && s.saidSomething("FillMeshHoles"));
    CHECK(s.doc.objects().size() == 2);  // nothing added or changed
    // Triangles are read on their three sides only (a triangle mesh was always reported with normals pointing different
    // ways): a triangulated box agrees, one face turned over does not.
    std::array<ON_3dPoint, 8> c{ON_3dPoint(0, 0, 0),  ON_3dPoint(10, 0, 0),  ON_3dPoint(10, 10, 0),  ON_3dPoint(0, 10, 0),
                                ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    ON_Mesh tri = *dn::meshBox(c, 2, 2, 2);
    tri.ConvertQuadsToTriangles();
    CHECK(dn::meshRepairReport(tri).clean());
    std::swap(tri.m_F[0].vi[0], tri.m_F[0].vi[1]);
    tri.m_F[0].vi[3] = tri.m_F[0].vi[2];
    tri.DestroyTopology();
    CHECK(!dn::meshRepairReport(tri).normalsAgree);
    // Nothing selected: it asks for meshes.
    s.doc.clearSelection();
    s.run.start("MeshRepair", "");
    CHECK(s.run.active() && s.run.promptLine().find("Select meshes") != std::string::npos);
    s.run.input(dn::Input::escape());
}

// Row 7 and the others: Axis=X|Y|Z on Cylinder, Cone, TruncatedCone and Tube.
TEST(b29_round_solids_axis)
{
    Session s;
    CHECK(s.line("Cylinder Axis=X 0,0,5 5 20"));
    CHECK(!s.saidSomething("not used"));
    ON_BoundingBox b = boxOf(s.last());
    std::printf("  Cylinder Axis=X: %.3f..%.3f x %.3f..%.3f x %.3f..%.3f\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y, b.m_min.z,
                b.m_max.z);
    CHECK(sized(b, 20, 10, 10, 1e-3) && near(b.m_min.x, 0, 1e-3) && near(b.m_min.z, 0, 1e-3));
    CHECK(s.line("Cylinder Axis=Y 0,0,5 5 20"));
    CHECK(sized(boxOf(s.last()), 10, 20, 10, 1e-3) && near(boxOf(s.last()).m_min.y, 0, 1e-3));
    CHECK(s.line("Cylinder Axis=Z 0,0,0 5 20"));
    CHECK(sized(boxOf(s.last()), 10, 10, 20, 1e-3));
    // Not remembered: the next one stands upright.
    CHECK(s.line("Cylinder 0,0,0 5 10"));
    CHECK(sized(boxOf(s.last()), 10, 10, 10, 1e-3) && near(boxOf(s.last()).m_max.z, 10, 1e-3));
    // A radius point with Axis=X: the radius measured square to X.
    CHECK(s.line("Cylinder Axis=X 0,0,5 7,0,10 20"));
    CHECK(sized(boxOf(s.last()), 20, 10, 10, 1e-3));
    // Two points across the base with Axis=Y.
    CHECK(s.line("Cylinder Axis=Y 2Point -5,0,5 5,0,5 8"));
    CHECK(sized(boxOf(s.last()), 10, 8, 10, 1e-3));
    // Vertical still works (a typed radius: along Y).
    CHECK(s.line("Cylinder Vertical=Yes 0,0,5 5 20"));
    CHECK(sized(boxOf(s.last()), 10, 20, 10, 1e-3));
    // Cone, TruncatedCone, Tube.
    CHECK(s.line("Cone Axis=X 0,0,5 5 20"));
    b = boxOf(s.last());
    CHECK(sized(b, 20, 10, 10, 1e-3) && near(b.m_min.x, 0, 1e-3));
    CHECK(s.line("TruncatedCone Axis=Y 0,0,5 5 10 2"));
    CHECK(sized(boxOf(s.last()), 10, 10, 10, 1e-3) && near(boxOf(s.last()).m_max.y, 10, 1e-3));
    CHECK(s.line("Tube Axis=X 0,0,5 5 4 10"));
    b = boxOf(s.last());
    CHECK(sized(b, 10, 10, 10, 1e-3) && near(b.m_max.x, 10, 1e-3));
    const auto* tube = ON_Brep::Cast(s.last().geometry.get());
    CHECK(tube && tube->IsSolid());
    // The prompt offers Axis; Torus does not.
    s.run.start("Cylinder", "");
    CHECK(s.run.promptLine().find("Axis=Z") != std::string::npos);
    s.run.input(dn::Input::typed("Axis"));
    CHECK(s.run.promptLine().find("Axis=X") != std::string::npos);
    s.run.input(dn::Input::escape());
    s.run.start("Torus", "");
    CHECK(s.run.promptLine().find("Axis") == std::string::npos);
    s.run.input(dn::Input::escape());
}

// The other SubD and mesh commands that ran at once on a selection and dropped options typed with their name (found by
// running every command with a SubD box or a mesh box selected): DupMeshEdge, FillMeshHoles, AddNgonsToMesh,
// SetPerFaceColorByFacePack, MaskByCavity.
TEST(b29_run_at_once_mesh_subd_options)
{
    {
        Session s;
        CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
        s.selectAll();
        CHECK(s.line("DupMeshEdge Edges=All"));  // a closed box has no naked edges: with Edges=All it has twelve
        CHECK(!s.saidSomething("not used"));
        CHECK(s.doc.objects().size() > 1);
    }
    {
        Session s;
        CHECK(s.line("MeshPlane XFaces=2 YFaces=2 0,0,0 10,10,0"));
        s.selectAll();
        CHECK(s.line("FillMeshHoles FillOuter=No"));
        CHECK(!s.saidSomething("not used"));
        CHECK(s.line("AddNgonsToMesh AngleTolerance=5"));
        CHECK(!s.saidSomething("not used"));
        CHECK(s.line("AddNgonsToMesh AngleTolerance=1"));  // put back (remembered)
    }
    {
        Session s;
        CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
        s.selectAll();
        CHECK(s.line("SetPerFaceColorByFacePack Clear=Yes"));
        CHECK(!s.saidSomething("not used"));
        s.selectAll();
        CHECK(s.line("MaskByCavity Amount=2"));
        CHECK(!s.saidSomething("not used"));
    }
}

// Last: the remembered options these tests changed, put back to their defaults for the tests that run after (MeshBox and
// MeshPlane 10 faces a side, DupMeshEdge Edges=Naked; SubDBox's 2 a side is its default already).
TEST(b29_zz_put_back_options)
{
    Session s;
    CHECK(s.line("MeshBox XFaces=10 YFaces=10 ZFaces=10 0,0,0 10,10,0 10"));
    CHECK(s.line("MeshPlane XFaces=10 YFaces=10 20,0,0 30,10,0"));
    s.selectOnly(s.last().id);
    CHECK(s.line("DupMeshEdge Edges=Naked"));
}

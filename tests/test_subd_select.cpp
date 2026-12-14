// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD part picking and symmetry (docs/commands/subd_select.md, section 5).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/SelectionFilter.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId lastId() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
};

// The Top view, 10 pixels a unit, the viewer above (farther is lower).
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 10, -p.y * 10); };
const std::function<double(const ON_3dPoint&)> fromAbove = [](const ON_3dPoint& p) { return 100 - p.z; };
ON_2dPoint at(double x, double y) { return ON_2dPoint(x * 10, -y * 10); }

// A tube of `around` x `up` faces round the z axis, radius 5, height 4 (open at both ends).
std::unique_ptr<ON_SubD> tube(int around, int up)
{
    dn::SubDNet net;
    for (int k = 0; k <= up; ++k)
        for (int i = 0; i < around; ++i) {
            const double a = 2 * ON_PI * i / around;
            net.pts.push_back(P(5 * std::cos(a), 5 * std::sin(a), 4.0 * k / up));
        }
    for (int k = 0; k < up; ++k)
        for (int i = 0; i < around; ++i) {
            const int a = k * around + i, b = k * around + (i + 1) % around;
            net.faces.push_back({a, b, b + around, a + around});
        }
    return dn::subdOfNet(net);
}

}  // namespace

TEST(subd_select_1_face_moves)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->FaceCount() == 24);
    // Cmd+Shift click on the top face's middle (the box 2 x 2 x 2): the face under it, nothing of the object selected.
    const dn::SubDPartPick pick = dn::pickSubDPart(s.doc, top, fromAbove, at(1, 1), dn::SubDPickAll);
    CHECK(pick && pick.part.kind == dn::SubDPartFace && pick.at.z > 3);
    // A click near a vertex takes the vertex, near an edge's middle the edge.
    const dn::SubDPartPick v = dn::pickSubDPart(s.doc, top, fromAbove, at(2, 2), dn::SubDPickAll);
    CHECK(v && v.part.kind == dn::SubDPartVertex);
    const dn::SubDPartPick e = dn::pickSubDPart(s.doc, top, fromAbove, at(2.03, 1), dn::SubDPickAll);
    CHECK(e && e.part.kind == dn::SubDPartEdge);
    const auto shown = dn::cachedSubDShown(s.doc.find(id)->geometry);
    CHECK(shown && shown->faceOwner.size() == size_t(shown->mesh.m_F.Count()) && shown->wireOwner.size() == shown->wire.size());
    s.doc.clearSelection();  // as a Cmd+Shift click does
    s.doc.selectSubDPart(pick.part);
    CHECK(s.doc.hasSubDParts() && s.doc.selected().empty());
    const auto pts = s.doc.selectedPoints();
    CHECK(pts.size() == 1 && pts.at(id).size() == 4);
    // Moved out by 1 (as the gumball does): the face's four points rise, the rest stay; one undo step back.
    const auto before = dn::subdControlPoints(*s.subd(id));
    s.type({"Move", "0,0,0", "0,0,1"});
    const auto after = dn::subdControlPoints(*s.subd(id));
    int moved = 0;
    for (size_t i = 0; i < before.size(); ++i) moved += after[i].DistanceTo(before[i]) > 1e-9;
    CHECK(moved == 4);
    // The smooth surface follows: its top is higher.
    CHECK(dn::subdSurfaceMesh(*s.subd(id)).BoundingBox().m_max.z > dn::subdSurfaceMesh(*sd).BoundingBox().m_max.z + 0.3);
    CHECK(s.doc.hasSubDParts());  // still picked: drag it on
    CHECK(s.doc.undo() && dn::subdControlPoints(*s.subd(id)) == before);
    // A box takes in the parts wholly inside it.
    s.doc.clearPointSelection();
    const auto inBox = dn::subdPartsInRect(s.doc, top, at(-1, 5), at(5, -1), false, dn::SubDPickFaces);
    CHECK(inBox.size() == 24 - 4 || inBox.size() == 24);  // seen from above the side faces project inside too
    // The filter's three kinds are in the panel's list.
    int kinds = 0;
    for (const auto& k : dn::filterKinds()) kinds += k.bit == dn::SelectSubDVertices || k.bit == dn::SelectSubDEdges || k.bit == dn::SelectSubDFaces;
    CHECK(kinds == 3);
    // Delete with a face picked takes it out.
    s.doc.selectSubDPart(pick.part);
    s.type({"Delete"});
    CHECK(s.subd(id) && s.subd(id)->FaceCount() == 23 && !s.subd(id)->IsSolid());
}

TEST(subd_select_2_loops)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    const ON_SubD* sd = s.subd(id);
    const dn::SubDIndex x = dn::subdIndex(*sd);
    const auto pts = dn::subdControlPoints(*sd);
    unsigned mid = 0;
    for (const auto& [eid, ab] : x.edges)
        if (std::abs(pts[size_t(ab.first)].z - 2) < 1e-9 && std::abs(pts[size_t(ab.second)].z - 2) < 1e-9) mid = eid;
    s.doc.selectSubDPart({id, dn::SubDPartEdge, mid});
    s.type({"SelEdgeLoop"});
    CHECK(dn::partsByObject(s.doc, dn::SubDPickEdges)[id].size() == 8);
    // Picked by a click while the command asks.
    s.doc.clearPointSelection();
    s.type({"SelEdgeRing"});
    CHECK(s.run.active() && s.run.prompt().subdParts == dn::SubDPickEdges);
    s.run.input(dn::Input::pickedEdge(id, int(mid), P(0, 0, 2)));
    s.run.input(dn::Input::enter());
    CHECK(dn::partsByObject(s.doc, dn::SubDPickEdges)[id].size() == 8);
    // SelFaceLoop: two side faces next to each other at the bottom row: the 8 faces round.
    s.doc.clearPointSelection();
    std::vector<unsigned> low;
    const dn::SubDNet net = dn::subdNet(*sd);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint c = net.center(int(f));
        if (std::abs(c.z - 1) < 1e-9 && std::abs(c.y) < 1e-9) low.push_back(x.faceIds[f]);
    }
    CHECK(low.size() == 2);
    s.type({"SelFaceLoop"});
    s.run.input(dn::Input::pickedFace(id, int(low[0]), P(1, 0, 1)));
    s.run.input(dn::Input::pickedFace(id, int(low[1]), P(3, 0, 1)));
    CHECK(!s.run.active() && dn::partsByObject(s.doc, dn::SubDPickFaces)[id].size() == 8);
    // SelSubDEdges Type=Crease: none on a smooth box; All: 48.
    s.doc.clearPointSelection();
    s.doc.setSelection({id});
    s.type({"SelSubDEdges"});
    CHECK(dn::partsByObject(s.doc, dn::SubDPickEdges)[id].size() == 48 && s.doc.selected().empty());
}

TEST(subd_select_4_reflect)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    s.doc.setSelection({id});
    // The plane x = 2 (through two points in Top).
    s.type({"Reflect", "2,0,0", "2,1,0"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 24);
    const ON_Symmetry sym = dn::subdSymmetry(*sd);
    CHECK(sym.IsSet() && sym.IsReflect());
    // Drag a point on one side: its mirror image follows; points on the plane stay on it (no split).
    auto pts = dn::subdControlPoints(*sd);
    size_t side = 0, onPlane = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (pts[i].x < 1e-9 && std::abs(pts[i].y - 2) < 1e-9 && std::abs(pts[i].z - 2) < 1e-9) side = i;
        if (std::abs(pts[i].x - 2) < 1e-9 && pts[i].z > 3.9 && std::abs(pts[i].y - 2) < 1e-9) onPlane = i;
    }
    s.doc.clearSelection();
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, int(side));
    s.doc.selectPoint(id, int(onPlane));
    s.type({"Move", "0,0,0", "-1,0,1"});
    sd = s.subd(id);
    const auto now = dn::subdControlPoints(*sd);
    CHECK(dn::pointsSymmetric(now, sym));
    CHECK(std::abs(now[onPlane].x - 2) < 1e-9 && std::abs(now[onPlane].z - 5) < 1e-9);
    CHECK(sd->IsValid() && sd->IsSolid());
    // The smooth surface stays mirror symmetric: as wide either side of x = 2.
    const ON_BoundingBox bb = dn::subdSurfaceMesh(*sd).BoundingBox();
    CHECK(std::abs((bb.m_min.x + bb.m_max.x) / 2 - 2) < 1e-6);
    // Topology changes keep it: extrude a face on one side, the other side gets its copy.
    s.doc.allPointsOff();
    const dn::SubDNet net = dn::subdNet(*sd);
    const dn::SubDIndex x = dn::subdIndex(*sd);
    int f = -1;
    for (size_t k = 0; k < net.faces.size(); ++k)
        if (net.normal(int(k)).x < -0.9) f = int(k);
    CHECK(f >= 0);
    s.doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[size_t(f)]});
    s.type({"ExtrudeSubD", "1"});
    sd = s.subd(id);
    CHECK(sd && sd->FaceCount() == 24 + 8 && dn::subdSymmetry(*sd).IsSet());
    // RemoveSymmetry: the shape stays, the link goes.
    s.doc.setSelection({id});
    const auto shape = dn::subdControlPoints(*s.subd(id));
    s.type({"RemoveSymmetry"});
    CHECK(!dn::subdSymmetry(*s.subd(id)).IsSet() && dn::subdControlPoints(*s.subd(id)) == shape);
}

TEST(subd_select_5_radiate)
{
    Session s;
    auto t = tube(12, 2);
    CHECK(t && t->IsValid());
    const dn::ObjectId id = s.doc.add(*t);
    s.doc.setSelection({id});
    s.type({"Radiate", "Count=6"});
    s.run.input(dn::Input::enter());  // the CPlane's z axis
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->FaceCount() == 24);
    const ON_Symmetry sym = dn::subdSymmetry(*sd);
    CHECK(sym.IsSet() && sym.RotationCount() == 6);
    // Change one copy: the other five follow.
    auto pts = dn::subdControlPoints(*sd);
    size_t i0 = 0;
    for (size_t i = 0; i < pts.size(); ++i)
        if (std::abs(pts[i].z - 2) < 1e-9 && pts[i].x > 4.9 && std::abs(pts[i].y) < 1e-9) i0 = i;
    auto moved = pts;
    moved[i0] = moved[i0] + ON_3dVector(2, 0, 0);
    auto changed = dn::subdWithControlPoints(*sd, moved);
    const auto now = dn::subdControlPoints(*changed);
    int far = 0;
    for (const auto& p : now) far += std::hypot(p.x, p.y) > 6.9;
    CHECK(far == 6 && dn::pointsSymmetric(now, sym));
    // RadiateFind finds the 12 copies a plain tube already has.
    const dn::ObjectId id2 = s.doc.add(*tube(12, 2));
    s.doc.setSelection({id2});
    s.type({"RadiateFind"});
    CHECK(dn::subdSymmetry(*s.subd(id2)).RotationCount() == 12);
}

TEST(subd_select_6_symmetry_saved)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    s.doc.setSelection({id});
    s.type({"Reflect", "X"});  // the plane across the CPlane's x through its origin: x = 0 (the box all on one side)
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && dn::subdSymmetry(*sd).IsSet() && sd->IsSolid());
    if (!sd) return;
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_subd_symmetry.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_SubD* r = back.objects().size() == 1 ? ON_SubD::Cast(back.objects().front().geometry.get()) : nullptr;
    CHECK(r && dn::subdSymmetry(*r).IsSet() && dn::subdSymmetry(*r).IsReflect());
    if (r) CHECK(dn::pointsSymmetric(dn::subdControlPoints(*r), dn::subdSymmetry(*r)));
    std::filesystem::remove(path);
}

// The user (2026-11-14): Ortho did not hold for Reflect's mirror plane. Its second point (and Radiate's axis end) names
// the first as the place Ortho measures from.
TEST(subd_select_reflect_ortho_base)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    s.doc.setSelection({s.lastId()});
    s.type({"Reflect", "2,0,0"});
    CHECK(s.run.active() && s.run.orthoBase() && s.run.orthoBase()->DistanceTo(ON_3dPoint(2, 0, 0)) < 1e-9);
    s.run.input(dn::Input::escape());
    s.doc.setSelection({s.lastId()});
    s.type({"Radiate", "0,0,0"});
    CHECK(s.run.active() && s.run.orthoBase() && s.run.orthoBase()->DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-9);
    s.run.input(dn::Input::escape());
}

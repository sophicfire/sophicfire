// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34C (docs/commands/ai_freeform.md): organic modelling with SubD for AI clients. Parts by a condition (a plane,
// the boundary, a loop, a ring, a group), named face groups that follow edits, a group thickened on its own (acceptance
// row 5), OffsetSubD's wall as thick as asked, ExtrudeSubD on symmetric picks and with symmetry editing, a cage from
// blocks, grow and bridge.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/SubD.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/ToolsFiles.h"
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
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        if (std::getenv("DN_DEBUG_34C"))
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    const dn::Object& last() const { return doc.objects().back(); }
    void selectOnly(dn::ObjectId id)
    {
        doc.clearSelection();
        doc.select(id);
    }
};

dn::json::Value where(const std::string& text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value();
}

std::vector<int> pick(const dn::Object& o, dn::PartKind k, const std::string& w)
{
    const auto t = dn::partTopo(o);
    std::string why;
    const auto got = dn::partsWhere(*t, k, where(w), &why);
    if (!got) std::printf("  where %s: %s\n", w.c_str(), why.c_str());
    return got ? *got : std::vector<int>{};
}

bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

const ON_SubD& subdOf(const dn::Object& o) { return *ON_SubD::Cast(o.geometry.get()); }

}  // namespace

// Parts on a plane, a loop, a ring, the boundary and by normal: the conditions an AI client used to work out by hand
// from list_edges' coordinates (33E candidate 8).
TEST(c34_where_plane_loop_ring_boundary)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000"));
    const dn::Object& box = s.last();
    // 2 x 2 x 2 faces: the bottom has 4 faces, 12 edges and 9 points on z = 0.
    CHECK(pick(box, dn::PartKind::Face, R"({"z": 0})").size() == 4);
    CHECK(pick(box, dn::PartKind::Edge, R"({"z": 0})").size() == 12);
    CHECK(pick(box, dn::PartKind::Vertex, R"({"z": 0})").size() == 9);
    // A closed box has no boundary.
    CHECK(pick(box, dn::PartKind::Edge, R"({"boundary": true})").empty());
    // The loop through an edge round the middle (z = 2000) goes all round: 8 edges, all at z 2000.
    const auto mid = pick(box, dn::PartKind::Edge, R"({"z": 2000})");
    CHECK(mid.size() == 8);
    const auto t = dn::partTopo(box);
    bool closed = false;
    const auto loop = dn::edgeLoop(*t, mid[0], &closed);
    std::printf("  loop through edge %d: %zu edges, closed %d\n", mid[0], loop.size(), int(closed));
    CHECK(loop.size() == 8 && closed);
    const std::set<int> midSet(mid.begin(), mid.end());
    CHECK(pick(box, dn::PartKind::Edge, "{\"loop\": " + std::to_string(mid[0]) + "}") == std::vector<int>(midSet.begin(), midSet.end()));
    // The ring through that edge crosses 8 faces round the box (over the top and under the bottom).
    std::vector<int> ringFaces;
    const auto ring = dn::edgeRing(*t, mid[0], &ringFaces, &closed);
    std::printf("  ring through edge %d: %zu edges, %zu faces, closed %d\n", mid[0], ring.size(), ringFaces.size(), int(closed));
    CHECK(ring.size() == 8 && ringFaces.size() == 8 && closed);
    CHECK(pick(box, dn::PartKind::Face, "{\"ring\": " + std::to_string(mid[0]) + "}").size() == 8);
    // Facing +x within 30 degrees, upper half: the two upper faces on +x.
    CHECK(pick(box, dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [0, -3000, 2000], "max": [3000, 3000, 4000]}})").size() == 2);
    // One half by side.
    CHECK(pick(box, dn::PartKind::Face, R"({"side": "+x"})").size() == 12);
    // Extraordinary points: a box cage's 8 corners have 3 edges.
    CHECK(pick(box, dn::PartKind::Vertex, R"({"extraordinary": true})").size() == 8);
    // An open SubD's boundary (box is not used after this: adding an object may move it).
    CHECK(s.line("SubDPlane 0,0,0 1000,1000,0"));
    const auto rim = pick(s.last(), dn::PartKind::Edge, R"({"boundary": true})");
    std::printf("  SubDPlane rim: %zu edges\n", rim.size());
    CHECK(!rim.empty());
    const auto rimLoop = dn::edgeLoop(*dn::partTopo(s.last()), rim[0], &closed);
    CHECK(rimLoop.size() == rim.size() && closed);
    // A bad key is refused with the keys it takes.
    std::string why;
    CHECK(!dn::partsWhere(*t, dn::PartKind::Face, where(R"({"zz": 0})"), &why) && why.find("loop") != std::string::npos);
}

// Mirror partners: the faces picked on +x and their partners on -x.
TEST(c34_mirror_partners)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000"));
    const auto t = dn::partTopo(s.last());
    const auto plusX = pick(s.last(), dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [0, -3000, 2000], "max": [3000, 3000, 4000]}})");
    const auto partners = dn::mirrorPartners(*t, dn::PartKind::Face, plusX, ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis), 1e-3);
    CHECK(partners.size() == 2);
    for (int p : partners) CHECK(p >= 0 && t->faceNormal[size_t(p)].x < -0.99);
}

// A face group named with name_object follows ExtrudeSubD (the picked faces keep their numbers as the new tops) and is
// still there after other faces are extruded.
TEST(c34_face_group_follows_edits)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000"));
    const dn::ObjectId id = s.last().id;
    const auto top = pick(s.last(), dn::PartKind::Face, R"({"z": 4000})");
    CHECK(top.size() == 4);
    std::map<int, dn::FaceLabel> labels;
    for (int f : top) {
        dn::FaceLabel l;
        l.name = "roof";
        CHECK(dn::placeSubDFaceLabel(subdOf(s.last()), f, l));
        labels[f] = l;
    }
    s.doc.beginUndo("name");
    CHECK(s.doc.setFaceLabels(id, labels));
    s.doc.endUndo();
    // Extrude the +x side faces: the roof faces stay where they are.
    const auto side = pick(*s.doc.find(id), dn::PartKind::Face, R"({"normal": [1, 0, 0]})");
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, side, dn::PartKind::Face, "set").why.empty());
    CHECK(s.line("ExtrudeSubD Mode=Region Direction=Normal 1000"));
    const auto roof = dn::groupFaces(*s.doc.find(id), "roof");
    std::printf("  roof after extruding +x: %zu faces\n", roof.size());
    CHECK(roof.size() == 4);
    for (int f : roof) CHECK(near(dn::partTopo(*s.doc.find(id))->faceCentre[size_t(f)].z, 4000, 1e-6));
    // Extrude the roof itself: the faces move up and keep the name.
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, roof, dn::PartKind::Face, "set").why.empty());
    CHECK(s.line("ExtrudeSubD Mode=Region Direction=Normal 500"));
    const auto roof2 = dn::groupFaces(*s.doc.find(id), "roof");
    CHECK(roof2.size() == 4);
    for (int f : roof2) CHECK(near(dn::partTopo(*s.doc.find(id))->faceCentre[size_t(f)].z, 4500, 1e-6));
    // The group picks by where too.
    CHECK(pick(*s.doc.find(id), dn::PartKind::Face, R"({"group": "roof"})").size() == 4);
    CHECK(pick(*s.doc.find(id), dn::PartKind::Edge, R"({"group_border": "roof"})").size() == 8);
    // Subdivided: each roof face's four pieces are roof.
    s.doc.clearPointSelection();
    s.selectOnly(id);
    CHECK(s.line("Subdivide"));
    const auto roof3 = dn::groupFaces(*s.doc.find(id), "roof");
    std::printf("  roof after subdividing: %zu faces\n", roof3.size());
    if (std::getenv("DN_DEBUG_34C"))
        for (int f : roof3) {
            const auto tt = dn::partTopo(*s.doc.find(id));
            std::printf("    face %d centre %g %g %g normal %g %g %g\n", f, tt->faceCentre[size_t(f)].x, tt->faceCentre[size_t(f)].y, tt->faceCentre[size_t(f)].z,
                        tt->faceNormal[size_t(f)].x, tt->faceNormal[size_t(f)].y, tt->faceNormal[size_t(f)].z);
        }
    CHECK(roof3.size() == 16);
}

// Acceptance row 5: a face group thickened by name: only that group changes and the new surface lies the thickness off
// the old one, evenly.
TEST(c34_thicken_group_only)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=4 YFaces=4 ZFaces=2 -4000,-4000,0 4000,4000,0 3000"));
    const dn::Object& o = s.last();
    const ON_SubD& sd = subdOf(o);
    // The middle four faces of the top.
    const auto group = pick(o, dn::PartKind::Face, R"({"z": 3000, "box": {"min": [-2000, -2000, 2900], "max": [2000, 2000, 3100]}})");
    CHECK(group.size() == 4);
    dn::SubDNet net = dn::subdNet(sd);
    const dn::SubDNet before = net;
    dn::OffsetMeasure m;
    std::string why;
    const auto sides = dn::thickenFaces(net, sd, group, 200, &m, &why);
    std::printf("  thicken 200: %zu side faces, measured %s, fit miss %g (%s)\n", sides.size(), m.text().c_str(), m.fitMiss, why.c_str());
    CHECK(sides.size() == 8);
    // Only that group changed: every point of every other face is where it was.
    const std::set<int> g(group.begin(), group.end());
    std::set<int> groupPts;
    for (int f : group) groupPts.insert(before.faces[size_t(f)].begin(), before.faces[size_t(f)].end());
    bool othersStill = true;
    for (size_t v = 0; v < before.pts.size(); ++v)
        if (!groupPts.count(int(v)) || true) {
            bool inOther = false;
            for (size_t f = 0; f < before.faces.size(); ++f)
                if (!g.count(int(f)))
                    for (int x : before.faces[f]) inOther = inOther || x == int(v);
            if (inOther && before.pts[v].DistanceTo(net.pts[v]) > 1e-9) othersStill = false;
        }
    CHECK(othersStill);
    // The new surface over the group (its rim creased): within 2 % of the thickness everywhere over the region.
    CHECK(m.fitMiss < 0.5);
    CHECK(m.min >= 200 * 0.98 && m.max <= 200 * 1.02);
    CHECK(near(m.mean, 200, 2));
    auto made = dn::subdOfNet(net, &sd, &why);
    CHECK(made && made->IsSolid());
    // A whole side of a coarse box as the group: its rim lies on the box's rounded edge, and near it the layer thins
    // (the answer says so); it never goes over the thickness by much.
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 12000,9000,0 5000"));
    const ON_SubD& sd2 = subdOf(s.last());
    const auto roof = pick(s.last(), dn::PartKind::Face, R"({"z": 5000})");
    CHECK(roof.size() == 4);
    dn::SubDNet net2 = dn::subdNet(sd2);
    dn::OffsetMeasure m2;
    CHECK(dn::thickenFaces(net2, sd2, roof, 200, &m2, &why).size() == 8);
    std::printf("  whole top thickened 200: %s miss %g\n", m2.text().c_str(), m2.fitMiss);
    // Batch 35: fitted over the whole region (least squares, then the worst places pulled in): within half the
    // thickness everywhere (it measured 0.16 to 231, mean 98 before; now about 102 to 295, mean 196); still not even, which the answer says.
    CHECK(m2.max <= 200 * 1.5 && m2.min >= 200 * 0.5 && m2.min < 200 * 0.9);
}

// 33E candidate 7: OffsetSubD Solid=Yes 300 gave walls of about 230; on the smooth surface it is 300.
TEST(c34_offset_subd_true_thickness)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 12000,9000,0 5000"));
    const dn::ObjectId id = s.last().id;
    s.selectOnly(id);
    CHECK(s.line("OffsetSubD Solid=Yes 300"));
    CHECK(s.saidSomething("off the old one"));
    const dn::Object& shell = s.last();
    CHECK(shell.id != id);
    const auto* sd = ON_SubD::Cast(shell.geometry.get());
    CHECK(sd && sd->IsSolid());
    const dn::WallResult w = dn::thinnestWall(shell.geometry, 0);
    std::printf("  wall: thinnest %g, thickest %g, mean %g (%zu samples)\n", w.thinnest, w.thickest, w.mean, w.samples);
    CHECK(w.measured);
    CHECK(near(w.mean, 300, 30));
    CHECK(w.thinnest >= 300 * 0.8);  // rays near the corners run slanted
    // The mean wall as the 33E judge measures it (2 x volume / area of both surfaces).
    const dn::Info d = dn::objectDetails(s.doc, shell);
    const double vol = d.get("volume") ? d.get("volume")->number : 0, area = d.get("area") ? d.get("area")->number : 0;
    std::printf("  2 x volume / area = %g\n", area > 0 ? 2 * vol / area : 0);
    CHECK(area > 0 && near(2 * vol / area, 300, 30));
    // The core: offsetting only (no solid) moves the smooth surface the distance out.
    dn::OffsetMeasure m;
    auto off = dn::subdOffsetTrue(subdOf(*s.doc.find(id)), 300, false, &m);
    std::printf("  offset 300 alone: %s\n", m.text().c_str());
    CHECK(off && near(m.mean, 300, 10) && m.min > 275 && m.max < 320);
    dn::setMirrorEdit({});
}

// 33E candidate 9: ExtrudeSubD on faces picked with select_parts (no click), symmetric picks give a symmetric result,
// and with symmetry editing on the mirror side is extruded too and the answer says it is symmetric.
TEST(c34_extrude_symmetric)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000"));
    const dn::ObjectId id = s.last().id;
    // The upper faces facing +x, -x, +y, -y (8 faces: two on each side).
    const auto sides = pick(s.last(), dn::PartKind::Face, R"({"box": {"min": [-3000, -3000, 2000], "max": [3000, 3000, 4000]}, "normal": [0, 0, 1], "angle": 95})");
    const auto wings = pick(s.last(), dn::PartKind::Face, R"({"box": {"min": [-3000, -3000, 2000], "max": [3000, 3000, 3999]}})");
    std::printf("  upper side faces: %zu (with top %zu)\n", wings.size(), sides.size());
    CHECK(wings.size() == 8);
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, wings, dn::PartKind::Face, "set").why.empty());
    CHECK(s.line("ExtrudeSubD Mode=Region Direction=Normal 4000"));
    const ON_BoundingBox b = dn::objectBox(s.doc, *s.doc.find(id));
    std::printf("  extruded box x %g..%g y %g..%g z %g..%g\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y, b.m_min.z, b.m_max.z);
    CHECK(near(b.m_min.x, -b.m_max.x, 1e-3) && near(b.m_min.y, -b.m_max.y, 1e-3));
    CHECK(b.m_max.x > 5000);
    // Symmetry editing: one side picked, both extruded, and the answer says so.
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000"));
    const dn::ObjectId id2 = s.last().id;
    CHECK(s.line("Symmetry Axis=X Enter"));
    const auto plusX = pick(s.last(), dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [0, -3000, 2000], "max": [3000, 3000, 4000]}})");
    CHECK(plusX.size() == 2);
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id2, plusX, dn::PartKind::Face, "set").why.empty());
    CHECK(s.line("ExtrudeSubD Mode=Region Direction=Normal 3000"));
    CHECK(s.saidSomething("Symmetry X: symmetric"));
    const ON_BoundingBox b2 = dn::objectBox(s.doc, *s.doc.find(id2));
    std::printf("  with Symmetry X: x %g..%g\n", b2.m_min.x, b2.m_max.x);
    CHECK(near(b2.m_min.x, -b2.m_max.x, 1e-3) && b2.m_max.x > 4500);
    CHECK(s.line("Symmetry Axis=Off Enter"));
    CHECK(!dn::mirrorEdit().on());
}

// subd_from_blocks: a box with a wing and a round top make one closed SubD inside the blocks.
TEST(c34_blocks_net)
{
    std::vector<dn::Block> blocks(3);
    blocks[0].box = ON_BoundingBox(ON_3dPoint(-3000, -3000, 0), ON_3dPoint(3000, 3000, 4000));
    blocks[1].box = ON_BoundingBox(ON_3dPoint(3000, -1000, 2000), ON_3dPoint(7000, 1000, 4000));
    blocks[2].cylinder = true;
    blocks[2].axis = 2;
    blocks[2].radius = 1500;
    blocks[2].centre = ON_3dPoint(0, 0, 4000);
    blocks[2].box = ON_BoundingBox(ON_3dPoint(-1500, -1500, 4000), ON_3dPoint(1500, 1500, 6000));
    std::string why;
    const dn::SubDNet net = dn::blocksNet(blocks, 2, &why);
    std::printf("  blocks: %zu points, %zu faces (%s)\n", net.pts.size(), net.faces.size(), why.c_str());
    CHECK(!net.faces.empty());
    auto s = dn::subdOfNet(net, nullptr, &why);
    CHECK(s && s->IsSolid());
    // Within the blocks' box, reaching out along +x past the body.
    const ON_Mesh m = dn::subdSurfaceMesh(*s, 2);
    const ON_BoundingBox b = m.BoundingBox();
    std::printf("  smooth box x %g..%g y %g..%g z %g..%g\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y, b.m_min.z, b.m_max.z);
    CHECK(b.m_max.x > 5000 && b.m_max.x <= 7000 + 1 && b.m_max.z > 5000 && b.m_max.z <= 6000 + 1);
    // Blocks touching only along an edge are refused.
    std::vector<dn::Block> edge(2);
    edge[0].box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 1, 1));
    edge[1].box = ON_BoundingBox(ON_3dPoint(1, 1, 0), ON_3dPoint(2, 2, 1));
    CHECK(dn::blocksNet(edge, 1, &why).faces.empty() && why.find("edge") != std::string::npos);
    // Apart: refused.
    edge[1].box = ON_BoundingBox(ON_3dPoint(5, 5, 0), ON_3dPoint(6, 6, 1));
    CHECK(dn::blocksNet(edge, 1, &why).faces.empty() && why.find("separate") != std::string::npos);
}

// grow along a path and bridge two regions: closed SubD afterwards.
TEST(c34_grow_and_bridge)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000"));
    const dn::Object& o = s.last();
    const ON_SubD& sd = subdOf(o);
    dn::SubDNet net = dn::subdNet(sd);
    const auto region = pick(o, dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [0, -3000, 2000], "max": [3000, 3000, 4000]}})");
    ON_3dPoint end;
    std::string why;
    const auto made = dn::growFaces(net, region, {ON_3dPoint(3000, 0, 3000), ON_3dPoint(6000, 0, 3500), ON_3dPoint(8000, 0, 5000)}, 6, 0.5, 0, &end, &why);
    std::printf("  grow: %zu faces, end %g,%g,%g (%s)\n", made.size(), end.x, end.y, end.z, why.c_str());
    CHECK(!made.empty() && near(end.x, 8000, 1) && near(end.z, 5000, 1));
    auto grown = dn::subdOfNet(net, &sd, &why);
    CHECK(grown && grown->IsSolid());
    // Bridge: an upper +x face to the -x face across: a tunnel.
    dn::SubDNet n2 = dn::subdNet(sd);
    const auto a = pick(o, dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [0, -1, 2000], "max": [3000, 3000, 4000]}})");
    const auto b = pick(o, dn::PartKind::Face, R"({"normal": [-1, 0, 0], "box": {"min": [-3000, -1, 2000], "max": [0, 3000, 4000]}})");
    CHECK(a.size() == 1 && b.size() == 1);
    const auto tube = dn::bridgeRegions(n2, a, b, 3, &why);
    std::printf("  bridge: %zu faces (%s)\n", tube.size(), why.c_str());
    CHECK(tube.size() == 12);
    auto bridged = dn::subdOfNet(n2, &sd, &why);
    CHECK(bridged && bridged->IsSolid());
    // Side by side facing the same way: refused.
    dn::SubDNet n3 = dn::subdNet(sd);
    const auto c = pick(o, dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [0, -3000, 2000], "max": [3000, 0, 4000]}})");
    CHECK(dn::bridgeRegions(n3, a, c, 2, &why).empty() && why.find("side by side") != std::string::npos);
}

// Crease with a bevel: the bevel's sides are hard, and the quality report counts them; smooth takes creases off.
TEST(c34_crease_bevel_quality)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 12000,9000,0 5000"));
    const dn::Object& o = s.last();
    dn::SubDNet net = dn::subdNet(subdOf(o));
    const auto ground = pick(o, dn::PartKind::Edge, R"({"z": 0, "boundary": false})");
    // The bottom's 12 edges; those round its rim are the foot (8), inner ones 4.
    CHECK(ground.size() == 12);
    const dn::SubDNumbering n = dn::subdNumbering(subdOf(o));
    std::vector<std::pair<int, int>> rim;
    const auto t = dn::partTopo(o);
    for (int e : ground) {
        bool toSide = false;
        for (int f : t->edgeFaces[size_t(e)]) toSide = toSide || std::abs(t->faceNormal[size_t(f)].z) < 0.5;
        if (toSide) rim.push_back(n.edges[size_t(e)]);
    }
    CHECK(rim.size() == 8);
    std::string why;
    const int hard = dn::creaseEdges(net, rim, true, 400, &why);
    std::printf("  bevel 400 and crease: %d edges creased (%s)\n", hard, why.c_str());
    CHECK(hard == 16);
    auto made = dn::subdOfNet(net, &subdOf(o), &why);
    CHECK(made && made->IsSolid());
    const dn::SubDQuality q = dn::subdQuality(dn::subdTopo(*made));
    CHECK(q.creased == 16 && q.open == 0);
    // Smooth all: the creases go.
    std::vector<int> all;
    for (size_t f = 0; f < net.faces.size(); ++f) all.push_back(int(f));
    CHECK(dn::smoothFaces(net, all, 2) >= 0);
    CHECK(net.creases.empty());
}

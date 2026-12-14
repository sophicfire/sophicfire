// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD modes, keys, gumball frames, picking where vertices are seen (docs/commands/subd_keys_modes.md, section 5;
// docs/commands/subd_select.md, 修正) and the SubD panel's level and display (docs/commands/subd_panel_display.md).
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/Gumball.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/SelectionFilter.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDModes.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDView.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    unsigned filter = dn::kFilterAll;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setSelectionFilterHooks([this] { return filter; }, [this](unsigned f) { filter = f; }, [] {});
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
        dn::setSubDView(dn::SubDView{});
    }
    ~Session() { dn::setSubDView(dn::SubDView{}); }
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

// The face of a SubD whose control corners' middle is nearest `c`.
unsigned faceNear(const ON_SubD& s, const ON_3dPoint& c)
{
    const dn::SubDNet net = dn::subdNet(s);
    const dn::SubDIndex x = dn::subdIndex(s);
    size_t best = 0;
    for (size_t f = 1; f < net.faces.size(); ++f)
        if (net.center(int(f)).DistanceTo(c) < net.center(int(best)).DistanceTo(c)) best = f;
    return x.faceIds[best];
}

}  // namespace

TEST(subd_modes_keys)
{
    using K = dn::SubDKeyAction::Kind;
    // Digits: the modes, from any mode.
    CHECK(dn::subdKeyAction('3', false, dn::SubDMode::Object).command == "SubDModeFace");
    CHECK(dn::subdKeyAction('0', false, dn::SubDMode::Face).command == "SubDModeObject");
    // Letters: nothing in object mode (they are typed on the command line), their command in a part mode.
    CHECK(dn::subdKeyAction('E', false, dn::SubDMode::Object).kind == K::None);
    CHECK(dn::subdKeyAction('E', false, dn::SubDMode::Face).command == "ExtrudeSubD");
    CHECK(dn::subdKeyAction('C', false, dn::SubDMode::Face).command == "SubDSplit");
    CHECK(dn::subdKeyAction('L', false, dn::SubDMode::Face).command == "SubDLoopCut");
    CHECK(dn::subdKeyAction('P', false, dn::SubDMode::Edge).command == "SubDCap");
    const auto j = dn::subdKeyAction('J', true, dn::SubDMode::Vertex);
    CHECK(j.command == "SubDRelax" && j.args == "Whole");
    CHECK(dn::subdKeyAction('J', false, dn::SubDMode::Vertex).args.empty());
    CHECK(dn::subdKeyAction('X', false, dn::SubDMode::Vertex).command == "Delete");
    const auto g = dn::subdKeyAction('R', false, dn::SubDMode::Face);
    CHECK(g.kind == K::Handles && g.handles == dn::GumballRotateHandles);
    CHECK(dn::subdKeyAction('B', false, dn::SubDMode::Edge).kind == K::BoxMode);
    const auto o = dn::subdKeyAction('O', true, dn::SubDMode::Face);
    CHECK(o.kind == K::ToOrigin && o.world);
    CHECK(dn::subdKeyAction('F', false, dn::SubDMode::Face).kind == K::ZoomSelected);
    CHECK(dn::subdKeyAction('Q', false, dn::SubDMode::Face).kind == K::None);
    CHECK(!dn::subdShortcuts().empty());
    // Card 77S: Help > SubD Shortcuts in English, every key that does something listed, the modes too.
    auto listed = [](const std::string& key) {
        for (const auto& r : dn::subdShortcuts())
            for (size_t i = 0; i <= r.keys.size();) {
                const size_t j = std::min(r.keys.find(" / ", i), r.keys.size());
                if (r.keys.substr(i, j - i) == key) return true;
                i = j + 3;
            }
        return false;
    };
    for (const auto& r : dn::subdShortcuts())
        for (char c : r.keys + r.what) CHECK((c & 0x80) == 0);
    for (char key : std::string("0123ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
        for (bool shift : {false, true})
            if (dn::subdKeyAction(key, shift, dn::SubDMode::Face).kind != K::None) {
                const std::string name = (shift ? "Shift+" : "") + std::string(1, key);
                if (!listed(name)) std::printf("    %s is not listed\n", name.c_str());
                CHECK(listed(name));
            }
    // The modes and their filters.
    CHECK(dn::subdModeOf(dn::kFilterAll) == dn::SubDMode::Object);
    CHECK(dn::subdModeOf(dn::SelectSubDVertices) == dn::SubDMode::Vertex);
    CHECK(dn::subdModeOf(dn::SelectSubDFaces) == dn::SubDMode::Face);
    CHECK(dn::subdModeOf(dn::SelectSubDFaces | dn::SelectSubDEdges) == dn::SubDMode::Object);
    CHECK(dn::subdModeFilter(dn::SubDMode::Edge, dn::kFilterAll) == dn::SelectSubDEdges);
    CHECK(dn::subdModeFilter(dn::SubDMode::Object, dn::SelectSubDEdges) == dn::kFilterAll);
    CHECK(dn::subdModeFilter(dn::SubDMode::Object, dn::SelectCurves) == dn::SelectCurves);
}

// Acceptance 4 (press 0: object mode, the selection cleared) and the mode commands.
TEST(subd_modes_4_commands)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    s.doc.setSelection({id});
    s.type({"SubDModeFace"});
    CHECK(s.filter == dn::SelectSubDFaces && s.doc.selected().empty());
    s.doc.selectSubDPart({id, dn::SubDPartFace, faceNear(*s.subd(id), P(1, 1, 4))});
    s.type({"SubDModeFace"});  // again: stays in face mode (unlike SelectionFilterFaces)
    CHECK(s.filter == dn::SelectSubDFaces && !s.doc.hasSubDParts());
    s.doc.selectSubDPart({id, dn::SubDPartFace, faceNear(*s.subd(id), P(1, 1, 4))});
    s.type({"SubDModeObject"});
    CHECK(s.filter == dn::kFilterAll && !s.doc.hasSubDParts() && s.doc.selected().empty());
}

// Acceptance 2 (a slanted face: the gumball's Z along its normal) and the edge frame.
TEST(subd_modes_2_gumball_frame)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    const unsigned topFace = faceNear(*s.subd(id), P(1, 1, 4));
    s.doc.selectSubDPart({id, dn::SubDPartFace, topFace});
    ON_Plane f = dn::gumballAxes(s.doc, dn::GumballAlign::Object, ON_xy_plane);
    CHECK(f.zaxis.IsParallelTo(ON_3dVector::ZAxis) == 1);
    CHECK(std::abs(f.xaxis * ON_3dVector::ZAxis) < 1e-9);
    // World keeps the world axes.
    CHECK(dn::gumballAxes(s.doc, dn::GumballAlign::World, ON_xy_plane).zaxis == ON_3dVector::ZAxis);
    // Slant the face: its outer corner (4,4,4) and the corner (0,4,4)... raise the y = 4 side of the top by 2.
    const ON_SubD* sd = s.subd(id);
    auto pts = dn::subdControlPoints(*sd);
    for (auto& p : pts)
        if (std::abs(p.z - 4) < 1e-9 && std::abs(p.y - 4) < 1e-9) p.z = 6;
    auto slanted = dn::subdWithControlPoints(*sd, pts);
    CHECK(slanted && s.doc.replace(id, *slanted));
    // The top face at x,y in 2..4 has corners at y = 2 (z 4) and y = 4 (z 6): normal (0, -1, 1) / sqrt 2.
    const unsigned slantFace = faceNear(*s.subd(id), P(3, 3, 5));
    s.doc.clearPointSelection();
    s.doc.selectSubDPart({id, dn::SubDPartFace, slantFace});
    f = dn::gumballAxes(s.doc, dn::GumballAlign::Object, ON_xy_plane);
    ON_3dVector want(0, -1, 1);
    want.Unitize();
    CHECK(f.zaxis * want > 0.999);
    // An edge: X along it, Z the mean of its two faces' normals (a box's top edge: half way between up and out).
    s.doc.clearPointSelection();
    s.type({"SubDBox", "10,0,0", "14,4,0", "4"});
    const dn::ObjectId id2 = s.lastId();
    const ON_SubD* b = s.subd(id2);
    const dn::SubDIndex x = dn::subdIndex(*b);
    const auto bp = dn::subdControlPoints(*b);
    unsigned edge = 0;
    for (const auto& [eid, ab] : x.edges) {
        const ON_3dPoint m = 0.5 * (bp[size_t(ab.first)] + bp[size_t(ab.second)]);
        if (m.DistanceTo(P(11, 0, 4)) < 1e-9) edge = eid;  // on the top's front edge, from x 10 to 12
    }
    CHECK(edge != 0);
    s.doc.selectSubDPart({id2, dn::SubDPartEdge, edge});
    f = dn::gumballAxes(s.doc, dn::GumballAlign::CPlane, ON_xy_plane);
    CHECK(f.xaxis.IsParallelTo(ON_3dVector::XAxis) != 0);
    ON_3dVector mean(0, -1, 1);
    mean.Unitize();
    CHECK(f.zaxis * mean > 0.999);
    // A vertex alone: the object's own frame.
    s.doc.clearPointSelection();
    s.doc.selectSubDPart({id2, dn::SubDPartVertex, x.vertexIds.front()});
    CHECK(!dn::subdPartFrame(s.doc).IsValid());
}

// Acceptance 5 (rotation snap 15°) and the G / R / S handle sets.
TEST(subd_modes_5_rotate_snap_handles)
{
    const dn::Projector flat = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 10, -p.y * 10); };
    dn::GumballShape g = dn::gumballShape(ON_xy_plane, 10, 100, flat);
    // Turning round Z from the X axis to 37 degrees: 37 free, 30 with 15 degree steps, 0 with 90.
    const double a = 37 * ON_PI / 180;
    const ON_Line from(P(10, 0, 5), P(10, 0, -5)), to(P(10 * std::cos(a), 10 * std::sin(a), 5), P(10 * std::cos(a), 10 * std::sin(a), -5));
    CHECK(std::abs(dn::gumballDrag(g, dn::GumballPart::RotateZ, from, to, ON_xy_plane).value - 37) < 1e-6);
    CHECK(std::abs(dn::gumballDrag(g, dn::GumballPart::RotateZ, from, to, ON_xy_plane, std::nullopt, false, 15).value - 30) < 1e-6);
    CHECK(std::abs(dn::gumballDrag(g, dn::GumballPart::RotateZ, from, to, ON_xy_plane, std::nullopt, false, 90).value) < 1e-6);
    // Handles: an arrow is found with all shown, not with only the rotation arcs.
    const ON_2dPoint onArrow = flat(P(3, 0, 0));
    CHECK(dn::gumballPick(g, flat, onArrow) == dn::GumballPart::MoveX);
    g.handles = dn::GumballRotateHandles;
    CHECK(dn::gumballPick(g, flat, onArrow) == dn::GumballPart::None);
    CHECK(dn::gumballPick(g, flat, flat(P(0, 0, 0))) == dn::GumballPart::None);  // no centre ball either
    g.handles = dn::GumballMoveHandles;
    CHECK(dn::gumballPick(g, flat, onArrow) == dn::GumballPart::MoveX);
    CHECK(dn::gumballHandleOf(dn::GumballPart::ScaleY) == dn::GumballScaleHandles);
}

// The picking fix (docs/commands/subd_select.md, 修正): vertices easy to hit, at the place they are seen.
TEST(subd_modes_vertex_picking)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "40,40,0", "40"});  // vertices 200 pixels apart
    const dn::ObjectId id = s.lastId();
    const dn::Object& o = *s.doc.find(id);
    // Smooth, the net not shown: limit points; the net shown: the control points.
    const auto limit = dn::subdVertexPoints(s.doc, o);
    CHECK(limit.size() == 26);
    ON_3dPoint corner = ON_3dPoint::UnsetPoint;  // the limit point of the control corner (40,40,40)
    const dn::SubDIndex x = dn::subdIndex(*s.subd(id));
    const auto cps = dn::subdControlPoints(*s.subd(id));
    unsigned cornerId = 0;
    for (size_t i = 0; i < x.vertexIds.size(); ++i)
        if (cps[i].DistanceTo(P(40, 40, 40)) < 1e-9) cornerId = x.vertexIds[i];
    for (const auto& [vid, p] : limit)
        if (vid == cornerId) corner = p;
    CHECK(corner.IsValid() && corner.DistanceTo(P(40, 40, 40)) > 3);
    // 15 pixels off the limit point (towards the top's middle): still that vertex in vertex mode; not with 7 px.
    const ON_2dPoint off = ON_2dPoint(top(corner).x - 10.6, top(corner).y + 10.6);
    dn::SubDPartPick p = dn::pickSubDPart(s.doc, top, fromAbove, off, dn::SubDPickVertices);
    CHECK(p && p.part.kind == dn::SubDPartVertex && p.part.comp == cornerId);
    CHECK(!dn::pickSubDPart(s.doc, top, fromAbove, off, dn::SubDPickVertices, 7.0, 7.0));
    // The nearest wins: between the corner and the next vertex, nearer the corner.
    p = dn::pickSubDPart(s.doc, top, fromAbove, at(corner.x - 0.4, corner.y), dn::SubDPickVertices);
    CHECK(p && p.part.comp == cornerId);
    // Seen from above, the box's bottom corners lie under the top: hidden in a shaded view, found in a wireframe one.
    unsigned bottomId = 0;
    for (size_t i = 0; i < x.vertexIds.size(); ++i)
        if (cps[i].DistanceTo(P(20, 20, 0)) < 1e-9) bottomId = x.vertexIds[i];
    p = dn::pickSubDPart(s.doc, top, fromAbove, at(20, 20), dn::SubDPickVertices);
    CHECK(p && p.part.comp != bottomId && p.at.z > 20);
    // The control net shown (the SubD panel): picked at the control point, and the marks drawn there.
    dn::SubDView v;
    v.showNet = true;
    dn::setSubDView(v);
    CHECK(dn::subdNetShown(s.doc, o));
    p = dn::pickSubDPart(s.doc, top, fromAbove, at(40.5, 40.5), dn::SubDPickVertices);
    CHECK(p && p.part.comp == cornerId && p.at.DistanceTo(P(40, 40, 40)) < 1e-9);
    s.doc.selectSubDPart(p.part);
    const auto marks = dn::subdPartMarks(s.doc);
    CHECK(marks.size() == 1 && marks[0].dots.size() == 1 && marks[0].dots[0].DistanceTo(P(40, 40, 40)) < 1e-9);
    // A box takes the control points where they are drawn.
    CHECK(dn::subdPartsInRect(s.doc, top, at(39, 41), at(41, 39), false, dn::SubDPickVertices).size() >= 1);
    // PointsOn shows the net too.
    dn::setSubDView(dn::SubDView{});
    CHECK(!dn::subdNetShown(s.doc, o));
    s.doc.setPointsOn(id, true);
    CHECK(dn::subdNetShown(s.doc, o));
    // With edges allowed too (Cmd+Shift), an edge next to a vertex can still be had.
    s.doc.setPointsOn(id, false);
    const dn::SubDPartPick e = dn::pickSubDPart(s.doc, top, fromAbove, at(20.3, 10), dn::SubDPickAll);
    CHECK(e && e.part.kind == dn::SubDPartEdge);
}

// The SubD panel (docs/commands/subd_panel_display.md): level 0 / 2 / 4, the level applied, remembered options.
TEST(subd_panel_level_apply)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId id = s.lastId();
    const auto g = s.doc.find(id)->geometry;
    // Acceptance 1: level 0 is the box (the control net), 2 and 4 finer.
    dn::SubDView v;
    v.level = 0;
    const unsigned gen = dn::subdViewGeneration();
    dn::setSubDView(v);
    CHECK(dn::subdViewGeneration() != gen);
    auto shown = dn::cachedSubDShown(g);
    CHECK(shown && shown->mesh.FaceCount() == 24);
    CHECK(dn::cachedMesh(g) && dn::cachedMesh(g)->faces.size() == 24);
    v.level = 2;
    dn::setSubDView(v);
    shown = dn::cachedSubDShown(g);
    CHECK(shown && shown->mesh.FaceCount() == 24 * 16);
    v.level = 4;
    dn::setSubDView(v);
    CHECK(dn::cachedSubDShown(g)->mesh.FaceCount() == 24 * 256);
    CHECK(dn::subdDisplayLevels(*s.subd(id)) == 4);
    // Acceptance 2: level 2 applied: 16 times the control faces, the same shape; the level back to Auto.
    v.level = 2;
    dn::setSubDView(v);
    const ON_Mesh before = dn::subdSurfaceMesh(*s.subd(id), 3);
    s.type({"SubDApplyLevel"});
    const ON_SubD* after = s.subd(id);
    CHECK(after && after->FaceCount() == 24 * 16 && after->VertexCount() > 26);
    CHECK(dn::subdView().level == -1);
    CHECK(dn::rememberedOption("SubDApplyLevel", "Level") == "2");
    const ON_Mesh now = dn::subdSurfaceMesh(*after, 1);
    // Every point of the new smooth surface lies on the old one (the old one's finest mesh, near enough).
    double worst = 0;
    for (int i = 0; i < now.m_V.Count(); i += 7) {
        double best = 1e300;
        for (int k = 0; k < before.m_V.Count(); ++k) best = std::min(best, ON_3dPoint(now.m_V[i]).DistanceTo(ON_3dPoint(before.m_V[k])));
        worst = std::max(worst, best);
    }
    CHECK(worst < 0.05);
    // One undo step back.
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 24);
    // Typed: a level of its own; 0 does nothing.
    s.run.start("SubDApplyLevel", "Level=1");
    CHECK(s.subd(id)->FaceCount() == 96);
    s.run.start("SubDApplyLevel", "0");
    CHECK(s.subd(id)->FaceCount() == 96);
    // Remembered options are kept by command and option, either case.
    dn::rememberOption("SubDSplit", "Direction", "Vertical");
    CHECK(dn::rememberedOption("subdsplit", "direction") == "Vertical");
    // The view's values are kept in range.
    v.opacity = 0.1;
    v.level = 9;
    v.gridLines = 5;
    dn::setSubDView(v);
    CHECK(dn::subdView().opacity == 0.3 && dn::subdView().level == 4 && dn::subdView().gridLines == 2);
}

// O: the selection moved to the origin, one undo step.
TEST(subd_modes_to_origin)
{
    Session s;
    s.type({"SubDBox", "10,10,0", "14,14,0", "4"});
    const dn::ObjectId id = s.lastId();
    s.doc.clearSelection();
    CHECK(dn::moveSelectionToOrigin(s.doc) == 0);  // nothing selected
    s.doc.setSelection({id});
    CHECK(dn::moveSelectionToOrigin(s.doc) == 1);
    const ON_BoundingBox b = s.subd(id)->BoundingBox();
    CHECK(b.Center().DistanceTo(ON_3dPoint::Origin) < 1e-9);
    CHECK(s.doc.undoName() == "SubDToOrigin" && s.doc.undo());
    CHECK(s.subd(id)->BoundingBox().Center().DistanceTo(P(12, 12, 2)) < 0.5);
}

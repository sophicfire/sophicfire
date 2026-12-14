// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card undo_edit_more (docs/commands/undo_edit_more.md): section 5's rows, and the other commands of the card.
#include <cmath>
#include <filesystem>
#include <string>

#include "core/Clipboard.h"
#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/ToolsFiles.h"
#include "core/UndoEditMore.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

dn::ObjectId addLine(dn::Document& doc, const ON_3dPoint& a, const ON_3dPoint& b)
{
    return doc.add(ON_LineCurve(a, b));
}

// A curve through control points (degree `degree`, clamped).
dn::ObjectId addNurbs(dn::Document& doc, const std::vector<ON_3dPoint>& cvs, int degree)
{
    ON_NurbsCurve nc(3, false, degree + 1, int(cvs.size()));
    for (int i = 0; i < int(cvs.size()); ++i) nc.SetCV(i, cvs[size_t(i)]);
    nc.MakeClampedUniformKnotVector();
    return doc.add(nc);
}

// One undo step that moves an object, as a command would.
void moveStep(dn::Document& doc, dn::ObjectId id, const ON_3dVector& v, const char* name = "Move")
{
    doc.beginUndo(name);
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(doc.find(id)->geometry->Duplicate()));
    g->Translate(v);
    doc.replace(id, *g);
    doc.endUndo();
}

ON_3dPoint startOf(const dn::Document& doc, dn::ObjectId id) { return ON_Curve::Cast(doc.find(id)->geometry.get())->PointAtStart(); }

bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

}  // namespace

// Row 1: five steps, UndoMultiple 3 goes back to after the second; RedoMultiple 2 forward two.
TEST(undo_multiple_and_redo_multiple)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    for (int i = 0; i < 5; ++i) {
        doc.beginUndo("Line");
        addLine(doc, P(i, 0), P(i, 1));
        doc.endUndo();
    }
    CHECK(doc.objects().size() == 5);
    CHECK(doc.undoNames().size() == 5);
    run.start("UndoMultiple");
    CHECK(run.active());
    run.typed("List");  // the steps listed, the command waits on
    CHECK(run.active());
    run.typed("3");
    CHECK(!run.active());
    CHECK(doc.objects().size() == 2);
    CHECK(doc.redoNames().size() == 3);
    run.start("RedoMultiple", "2");
    CHECK(doc.objects().size() == 4);
    CHECK(doc.redoNames().size() == 1);
    // More than there are: all of them.
    run.start("UndoMultiple", "10");
    CHECK(doc.objects().empty());
    CHECK(!doc.canUndo());
    run.start("UndoMultiple");  // nothing to undo: ends at once
    CHECK(!run.active());
    // UndoMultiple and RedoMultiple make no steps of their own.
    run.start("RedoMultiple", "5");
    CHECK(doc.objects().size() == 5);
    CHECK(doc.undoNames().size() == 5 && !doc.canRedo());
}

// Row 2: A changed, then B; UndoSelected on A takes back A's change only.
TEST(undo_selected_undoes_only_that_object)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId a = addLine(doc, P(0, 0), P(1, 0)), b = addLine(doc, P(0, 5), P(1, 5));
    moveStep(doc, a, ON_3dVector(0, 0, 3));
    moveStep(doc, b, ON_3dVector(0, 0, 7));
    doc.setSelection({a});
    run.start("UndoSelected");
    CHECK(!run.active());
    CHECK(near(startOf(doc, a), P(0, 0)));     // back to before its change
    CHECK(near(startOf(doc, b), P(0, 5, 7)));  // B as it is
    CHECK(doc.isSelected(a));
    // It is a step of its own: Undo puts A's change back.
    CHECK(doc.undoName() == "UndoSelected");
    run.start("Undo");
    CHECK(near(startOf(doc, a), P(0, 0, 3)));
    // Both changed in one step: only the selected one goes back.
    doc.beginUndo("Move both");
    for (dn::ObjectId id : {a, b}) {
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(doc.find(id)->geometry->Duplicate()));
        g->Translate(ON_3dVector(10, 0, 0));
        doc.replace(id, *g);
    }
    doc.endUndo();
    doc.setSelection({b});
    run.start("UndoSelected");
    CHECK(near(startOf(doc, b), P(0, 5, 7)));
    CHECK(near(startOf(doc, a), P(10, 0, 3)));
    // An object no step changed: said, nothing done.
    const dn::ObjectId c = addLine(doc, P(0, 9), P(1, 9));  // outside any step
    doc.setSelection({c});
    const size_t steps = doc.undoNames().size();
    run.start("UndoSelected");
    CHECK(doc.find(c) && doc.undoNames().size() == steps);
    // Made in its last step: undoing that step there takes it away.
    doc.beginUndo("Line");
    const dn::ObjectId d = addLine(doc, P(0, 20), P(1, 20));
    doc.endUndo();
    doc.setSelection({d});
    run.start("UndoSelected");
    CHECK(doc.find(d) == nullptr);
}

// Row 3: ClearUndo, confirmed, leaves nothing to undo.
TEST(clear_undo_asks_then_clears)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    for (int i = 0; i < 3; ++i) moveStep(doc, i == 0 ? addLine(doc, P(0, 0), P(1, 0)) : doc.objects().front().id, ON_3dVector(1, 0, 0));
    run.start("Undo");
    CHECK(doc.canUndo() && doc.canRedo());
    run.start("ClearUndo");
    CHECK(run.active());  // asks first
    run.typed("No");
    CHECK(!run.active() && doc.canUndo());
    run.start("ClearUndo");
    run.input(dn::Input::enter());  // Enter clears
    CHECK(!doc.canUndo() && !doc.canRedo());
    run.start("Undo");
    CHECK(!doc.canUndo());
    run.start("ClearUndo");  // empty already: said, nothing asked
    CHECK(!run.active());
}

// Row 4: Weight 2 on the middle control point of an arc: rational, the shape as the weight says.
TEST(weight_on_middle_control_point)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // A parabola (degree 2, not rational): C(1/2) = (P0 + 2w P1 + P2) / (2 + 2w) once P1 weighs w.
    const dn::ObjectId id = addNurbs(doc, {P(0, 0), P(1, 1), P(2, 0)}, 2);
    CHECK(!ON_NurbsCurve::Cast(doc.find(id)->geometry.get())->IsRational());
    doc.setPointsOn(id, true);
    doc.selectPoint(id, 1, true);
    run.start("Weight");
    CHECK(run.active());
    run.typed("2");
    CHECK(!run.active());
    const auto* n = ON_NurbsCurve::Cast(doc.find(id)->geometry.get());
    CHECK(n && n->IsRational());
    CHECK(n && std::abs(n->Weight(1) - 2) < 1e-12);
    CHECK(near(dn::controlPoints(*doc.find(id)->geometry)[1], P(1, 1)));  // the point stays where it is
    CHECK(n && near(n->PointAt(n->Domain().Mid()), P(1, 4.0 / 6.0), 1e-9));
    CHECK(doc.undoName() == "Weight");  // one step
    CHECK(doc.isPointSelected(id, 1));

    // A quarter arc (its NURBS form is rational already, the middle weight cos 45°).
    const dn::ObjectId arc = doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_xy_plane, 10), ON_PI / 2)));
    doc.setPointsOn(arc, true);
    doc.clearPointSelection();
    doc.selectPoint(arc, 1, true);
    run.start("Weight", "2");
    const auto* m = ON_NurbsCurve::Cast(doc.find(arc)->geometry.get());
    CHECK(m && std::abs(m->Weight(1) - 2) < 1e-12);
    if (m) {
        const ON_3dPoint p0 = P(10, 0), p1 = P(10, 10), p2 = P(0, 10);
        const ON_3dPoint expect = (p0 + 4.0 * p1 + p2) / 6.0;
        CHECK(near(m->PointAt(m->Domain().Mid()), expect, 1e-9));
        CHECK(near(m->PointAtStart(), p0) && near(m->PointAtEnd(), p2));  // the ends stay
    }
    // Out of range: asked again.
    doc.selectPoint(arc, 1, true);
    run.start("Weight");
    run.typed("500");
    CHECK(run.active());
    run.input(dn::Input::escape());
    // An untrimmed surface: rational too, the corner stays.
    ON_3dPoint corners[8] = {P(0, 0), P(4, 0), P(4, 4), P(0, 4), P(0, 0, 1), P(4, 0, 1), P(4, 4, 1), P(0, 4, 1)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    std::unique_ptr<ON_Brep> face(box->DuplicateFace(0, false));
    std::string why;
    auto w = dn::withWeight(*face, {0}, 3, &why);
    CHECK(w != nullptr);
    if (const auto* b = w ? ON_Brep::Cast(w.get()) : nullptr) {
        ON_NurbsSurface s;
        b->m_F[0].GetNurbForm(s);
        CHECK(s.IsRational());
        CHECK(dn::controlPointWeight(*w, 0).value_or(0) == 3);
    }
    CHECK(dn::withWeight(*box, {0}, 2, &why) == nullptr && !why.empty());  // a polysurface: said why
}

// Row 5: SelFacesToBoundary on a face of a creased box takes that face only; across smooth edges it goes on.
TEST(sel_faces_to_boundary)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_3dPoint corners[8] = {P(0, 0), P(4, 0), P(4, 4), P(0, 4), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    std::unique_ptr<ON_SubD> creased(ON_SubD::CreateSubDBox(corners, ON_SubDEdgeTag::Crease, 1, 1, 1, nullptr));
    std::unique_ptr<ON_SubD> smooth(ON_SubD::CreateSubDBox(corners, ON_SubDEdgeTag::Smooth, 1, 1, 1, nullptr));
    std::unique_ptr<ON_SubD> split(ON_SubD::CreateSubDBox(corners, ON_SubDEdgeTag::Crease, 2, 2, 2, nullptr));
    CHECK(creased && smooth && split);
    if (!creased || !smooth || !split) return;
    const unsigned f0 = creased->FirstFace()->m_id;
    CHECK(dn::subdFacesToBoundary(*creased, f0).size() == 1);
    CHECK(dn::subdFacesToBoundary(*smooth, smooth->FirstFace()->m_id).size() == 6);
    CHECK(dn::subdFacesToBoundary(*split, split->FirstFace()->m_id).size() == 4);  // one side of the box, cut in four

    const dn::ObjectId id = doc.add(*creased);
    const auto* s = ON_SubD::Cast(doc.find(id)->geometry.get());
    const unsigned f = s->FirstFace()->m_id;
    run.start("SelFacesToBoundary");
    CHECK(run.active() && run.prompt().subdParts != 0);
    run.input(dn::Input::pickedFace(id, int(f), P(2, 2, 0)));
    CHECK(doc.subdParts().size() == 1);
    CHECK(doc.isSubDPartSelected({id, dn::SubDPartFace, f}));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    // A face picked first: the command grows it at once.
    const dn::ObjectId id2 = doc.add(*split);
    const auto* s2 = ON_SubD::Cast(doc.find(id2)->geometry.get());
    doc.setSubDParts({{id2, dn::SubDPartFace, s2->FirstFace()->m_id}});
    run.start("SelFacesToBoundary");
    CHECK(!run.active());
    CHECK(doc.subdParts().size() == 4);
}

// Row 6: SetRedrawOff, Move 100 objects, SetRedrawOn, played from a command file: off all the while, on at the end, the
// objects moved.
TEST(set_redraw_off_around_a_move)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    int changes = 0;
    dn::redrawChanged() = [&] { ++changes; };
    std::vector<bool> offWhenEnded;
    run.onFinished([&](const std::string& name) {
        offWhenEnded.push_back(dn::redrawOff());
        player.commandEnded(true);
        dn::redrawCommandEnded(name, player.playing());
    });
    run.onCancelled([&](const std::string& name) {
        player.commandEnded(false);
        dn::redrawCommandEnded(name, player.playing());
    });
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 100; ++i) ids.push_back(addLine(doc, P(i, 0), P(i, 1)));
    doc.setSelection(ids);
    player.play(dn::commandFileLines("SetRedrawOff\nMove 0,0,0 0,0,5\nSetRedrawOn\n"), "redraw.txt");
    CHECK(player.stoppedAt() == -1);
    CHECK(offWhenEnded.size() == 3);
    if (offWhenEnded.size() == 3) CHECK(offWhenEnded[0] && offWhenEnded[1] && !offWhenEnded[2]);  // off through the Move
    CHECK(!dn::redrawOff());
    CHECK(changes == 2);  // off once, on once: no redraw in between
    bool allMoved = true;
    for (dn::ObjectId id : ids) allMoved = allMoved && std::abs(startOf(doc, id).z - 5) < 1e-9;
    CHECK(allMoved);

    // A file that forgets SetRedrawOn: on again once it ends (the window looks once the file has stopped).
    player.play(dn::commandFileLines("SetRedrawOff\nMove 0,0,0 0,0,1\n"), "forgot.txt");
    CHECK(!player.playing());
    CHECK(dn::redrawOff());  // the last command ended while the file still played
    CHECK(dn::redrawCommandEnded(std::string(), false));
    CHECK(!dn::redrawOff());

    // Typed on its own: on again when the next command ends.
    run.typed("SetRedrawOff");
    CHECK(dn::redrawOff());
    run.start("Move");
    run.typed("0,0,0");
    run.typed("1,0,0");
    CHECK(!run.active());
    CHECK(!dn::redrawOff());
    dn::redrawChanged() = nullptr;
}

// Row 7: EditPtOn, an edit point dragged: the curve passes through where it went; the other edit points stay.
TEST(edit_points_drag)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = addNurbs(doc, {P(0, 0), P(2, 3), P(5, -1), P(8, 2), P(10, 0)}, 3);
    const dn::ObjectId line = addLine(doc, P(0, 10), P(5, 10));
    doc.setSelection({id, line});
    run.start("EditPtOn");
    CHECK(!run.active());
    CHECK(doc.editPointsOn(id) && doc.pointsOn(id));
    CHECK(doc.editPointsOn(line));  // lines are curves too: their edit points are their ends
    CHECK(dn::shownPoints(doc, line).size() == 2 && near(dn::shownPoints(doc, line)[1], P(5, 10)));
    const auto* c = ON_Curve::Cast(doc.find(id)->geometry.get());
    const auto pts = dn::shownPoints(doc, id);
    CHECK(pts.size() == 5);
    const auto ts = dn::editPointParameters(*c);
    bool onCurve = ts.size() == pts.size();
    for (size_t i = 0; onCurve && i < pts.size(); ++i) onCurve = near(c->PointAt(ts[i]), pts[i], 1e-9);
    CHECK(onCurve);
    CHECK(!near(pts[2], dn::controlPoints(*c)[2]));  // not the control points

    // Dragged as the window does (Move on a picked point goes the same way).
    doc.selectPoint(id, 2, true);
    const ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dVector(0, 4, 1));
    auto g = dn::transformedTarget(doc, id, xf);
    CHECK(g != nullptr);
    if (!g) return;
    doc.beginUndo("Drag control points");
    doc.replace(id, *g);
    doc.endUndo();
    const auto* moved = ON_Curve::Cast(doc.find(id)->geometry.get());
    CHECK(near(moved->PointAt(ts[2]), pts[2] + ON_3dVector(0, 4, 1), 1e-7));
    const auto after = dn::shownPoints(doc, id);
    bool othersStay = after.size() == pts.size();
    for (size_t i = 0; othersStay && i < pts.size(); ++i)
        if (i != 2) othersStay = near(after[i], pts[i], 1e-7);
    CHECK(othersStay);
    // PointsOn shows control points again.
    doc.setPointsOn(id, true);
    CHECK(!doc.editPointsOn(id));

    // A periodic curve and a circle: through the moved point too.
    ON_NurbsCurve circle;
    ON_Circle(ON_xy_plane, 5).GetNurbForm(circle);
    const auto ep = dn::editPoints(circle);
    CHECK(ep.size() == dn::controlPoints(circle).size());
    auto shifted = ep;
    shifted[1] += ON_3dVector(0, 0, 2);
    auto c2 = dn::withEditPoints(circle, shifted);
    CHECK(c2 != nullptr);
    if (c2) {
        const auto ep2 = dn::editPoints(*c2);
        bool same = ep2.size() == shifted.size();
        for (size_t i = 0; same && i < ep2.size(); ++i) same = near(ep2[i], shifted[i], 1e-7);
        CHECK(same);
    }
}

TEST(handlebar_edit_meets_point_and_tangent)
{
    ON_NurbsCurve nc(3, false, 4, 6);
    const ON_3dPoint cvs[6] = {P(0, 0), P(2, 2), P(4, -1), P(6, 3), P(8, 0), P(10, 1)};
    for (int i = 0; i < 6; ++i) nc.SetCV(i, cvs[i]);
    nc.MakeClampedUniformKnotVector();
    const double t = nc.Domain().ParameterAt(0.4);
    const ON_3dPoint to = nc.PointAt(t) + ON_3dVector(0, 1.5, 0.5);
    const ON_3dVector tangent(3, 2, 0);
    auto out = dn::handlebarEdit(nc, t, to, &tangent);
    CHECK(out != nullptr);
    if (out) {
        ON_3dPoint p;
        ON_3dVector d;
        out->Ev1Der(t, p, d);
        CHECK(near(p, to, 1e-7));
        CHECK((d - tangent).Length() < 1e-6);
        CHECK(near(out->PointAtStart(), P(0, 0), 2.0));  // a small change: the ends do not fly off
    }
    // Through the command: pick, move, keep the tangent.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = doc.add(nc);
    run.start("HBar");
    run.input(dn::Input::pickedCurve(id, nc.PointAt(t)));
    CHECK(run.active());
    run.typed("Along");  // free, not along the tangent
    const ON_3dPoint target = nc.PointAt(t) + ON_3dVector(0, 0, 2);
    run.input(dn::Input::picked(target));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto* c = ON_Curve::Cast(doc.find(id)->geometry.get());
    double tc = 0;
    CHECK(c && c->GetNurbFormParameterFromCurveParameter(t, &tc));
    CHECK(c && near(c->PointAt(t), target, 1e-6));
    // A line cannot be bent.
    CHECK(dn::handlebarEdit(ON_LineCurve(P(0, 0), P(1, 0)), 0.5, P(0.5, 1), nullptr) == nullptr);
}

TEST(invert_and_lock)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId a = addLine(doc, P(0, 0), P(1, 0)), b = addLine(doc, P(0, 1), P(1, 1)), c = addLine(doc, P(0, 2), P(1, 2));
    doc.setSelection({a});
    run.start("InvertandLock");
    CHECK(!doc.find(a)->locked && doc.find(b)->locked && doc.find(c)->locked);
    CHECK(doc.isSelected(a));
    CHECK(doc.undoName() == "InvertandLock");
    run.start("Undo");
    CHECK(!doc.find(b)->locked && !doc.find(c)->locked);
    doc.clearSelection();
    run.start("InvertAndLock");  // any case
    CHECK(!doc.find(b)->locked);  // nothing selected: nothing locked
}

TEST(remove_per_face_colors)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_3dPoint corners[8] = {P(0, 0), P(4, 0), P(4, 4), P(0, 4), P(0, 0, 1), P(4, 0, 1), P(4, 4, 1), P(0, 4, 1)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    box->m_F[0].SetPerFaceColor(ON_Color(255, 0, 0));
    box->m_F[2].SetPerFaceColor(ON_Color(0, 255, 0));
    const dn::ObjectId id = doc.add(*box);
    const dn::ObjectId plain = addLine(doc, P(0, 0), P(1, 0));
    auto colours = [&] {
        int n = 0;
        const auto* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        for (int f = 0; f < b->m_F.Count(); ++f) n += b->m_F[f].PerFaceColor() != ON_Color::UnsetColor ? 1 : 0;
        return n;
    };
    CHECK(colours() == 2);
    doc.setSelection({id, plain});
    run.start("RemovePerFaceColors");
    CHECK(colours() == 0);
    CHECK(doc.undoName() == "RemovePerFaceColors");
    run.start("Undo");
    CHECK(colours() == 2);  // the stored geometry was not changed in place
    // A mesh's colours.
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, 0)), m.m_V.Append(ON_3fPoint(1, 0, 0)), m.m_V.Append(ON_3fPoint(0, 1, 0));
    ON_MeshFace& face = m.m_F.AppendNew();
    face.vi[0] = 0, face.vi[1] = 1, face.vi[2] = 2, face.vi[3] = 2;
    m.m_C.Append(ON_Color(1, 2, 3)), m.m_C.Append(ON_Color(1, 2, 3)), m.m_C.Append(ON_Color(1, 2, 3));
    int removed = 0;
    auto clean = dn::withoutPerFaceColors(m, &removed);
    CHECK(clean && removed == 3 && ON_Mesh::Cast(clean.get())->m_C.Count() == 0);
    CHECK(dn::withoutPerFaceColors(*clean) == nullptr);  // none left
}

TEST(paste_change_to_current_layer)
{
    dn::Document doc;
    const dn::ObjectId a = addLine(doc, P(0, 0), P(1, 0));
    CHECK(doc.find(a)->layer == doc.currentLayer());
    const std::string bytes = dn::objectsToBytes(doc, {a});
    const int other = doc.currentLayer() == 0 ? 1 : 0;
    CHECK(int(doc.layers().size()) > 1);
    doc.setCurrentLayer(other);
    doc.beginUndo("PasteChangeToCurrentLayer");
    const auto ids = dn::pasteToCurrentLayer(doc, bytes);
    doc.endUndo();
    CHECK(ids.size() == 1);
    CHECK(!ids.empty() && doc.find(ids[0])->layer == other);
    CHECK(doc.find(a)->layer != other);  // the original stays
    doc.undo();
    CHECK(doc.objects().size() == 1);  // one step
}

TEST(save_geometry_only)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    addLine(doc, P(0, 0), P(1, 0));
    const dn::ObjectId b = addLine(doc, P(0, 1), P(1, 1));
    doc.setObjectLayer(b, 1);
    dn::NamedView v;
    v.name = "Saved";
    v.view.m_vp = ON_Viewport::DefaultTopViewYUp;
    doc.setNamedViews({v});
    doc.setNamedCPlanes({{"Tilted", ON_Plane(P(0, 0), ON_3dVector(1, 0, 1))}});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_geometry_only.3dm").string();
    std::filesystem::remove(path);
    run.start("SaveGeometryOnly", "\"" + path + "\"");
    CHECK(!run.active());
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 2);
    CHECK(back.layers().size() == doc.layers().size());
    bool layerKept = false;
    for (const auto& o : back.objects()) layerKept = layerKept || o.layer == 1;
    CHECK(layerKept);
    CHECK(back.namedViews().empty());   // no views
    CHECK(back.namedCPlanes().empty()); // no construction planes
    // Without ".3dm" it is added.
    const std::string bare = (std::filesystem::temp_directory_path() / "dnurbs_test_geometry_only_2").string();
    std::filesystem::remove(bare + ".3dm");
    run.start("SaveGeometryOnly", bare);
    CHECK(std::filesystem::exists(bare + ".3dm"));
    CHECK(!doc.canUndo());  // saving is no change of the model
}

TEST(clear_all_meshes)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_3dPoint corners[8] = {P(0, 0), P(4, 0), P(4, 4), P(0, 4), P(0, 0, 1), P(4, 0, 1), P(4, 4, 1), P(0, 4, 1)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::ObjectId id = doc.add(*box);
    const auto before = dn::cachedMesh(doc.find(id)->geometry);
    CHECK(before && dn::cachedMesh(doc.find(id)->geometry) == before);  // kept
    size_t count = 0;
    CHECK(dn::clearDisplayMeshes(&count) > 0);
    CHECK(count >= 1);
    const auto after = dn::cachedMesh(doc.find(id)->geometry);
    CHECK(after && after != before);  // made again
    CHECK(after && after->faces.size() == before->faces.size());
    run.start("ClearAllMeshes");
    CHECK(!run.active() && !doc.canUndo());
}

TEST(drag_mode_remembered_and_constraints)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    int changed = 0;
    dn::dragModeChanged() = [&] { ++changed; };
    run.start("DragMode");
    CHECK(run.active());
    run.typed("View");
    CHECK(dn::dragMode() == dn::DragMode::View);
    run.start("DragMode", "ControlPolygon");
    CHECK(dn::dragMode() == dn::DragMode::ControlPolygon);
    CHECK(changed == 2);
    CHECK(dn::dragModeNamed("uvn") == dn::DragMode::UVN && !dn::dragModeNamed("Sideways"));

    // ControlPolygon on a curve: along the line between the point's neighbours.
    const dn::ObjectId id = addNurbs(doc, {P(0, 0), P(2, 0), P(4, 4), P(6, 0)}, 3);
    const ON_Plane top = ON_xy_plane;
    dn::DragConstraint c = dn::dragConstraint(doc, id, 2, P(4, 4), dn::DragMode::ControlPolygon, top, top);
    CHECK(c.alongLine);
    // A mouse ray straight down at (5, 9) moves the point along (4,0) direction only: from (4,4) to (5,4).
    const ON_Line rayStart(P(4, 4, 10), P(4, 4, -10)), rayNow(P(5, 9, 10), P(5, 9, -10));
    const ON_3dVector d = dn::dragMove(c, rayStart, rayNow);
    CHECK(std::abs(d.y) < 1e-9 && std::abs(d.x - 1) < 1e-9);
    // View: across the view's plane (a front view: x and z).
    ON_Plane front(P(0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);
    c = dn::dragConstraint(doc, id, 2, P(4, 4), dn::DragMode::View, top, front);
    const ON_3dVector dv = dn::dragMove(c, ON_Line(P(4, -10, 4), P(4, 10, 4)), ON_Line(P(6, -10, 7), P(6, 10, 7)));
    CHECK((dv - ON_3dVector(2, 0, 3)).Length() < 1e-9);
    // World, looking along the floor: the view's plane instead.
    c = dn::dragConstraint(doc, id, 2, P(4, 4), dn::DragMode::World, top, front);
    CHECK(std::abs(c.plane.zaxis * ON_3dVector::YAxis) > 0.99);
    // UVN on a curve: a plane holding the tangent.
    c = dn::dragConstraint(doc, id, 1, P(2, 0), dn::DragMode::UVN, top, top);
    const auto* crv = ON_Curve::Cast(doc.find(id)->geometry.get());
    CHECK(std::abs(c.plane.zaxis * crv->TangentAt(dn::editPointParameters(*crv)[1])) < 1e-9);
    dn::setDragMode(dn::DragMode::CPlane);
    dn::dragModeChanged() = nullptr;
}

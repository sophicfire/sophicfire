// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Construction history (docs/commands/history.md, section 5 and the ten commands that record it).
#include <cmath>
#include <cstdlib>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

dn::ObjectId addCircle(dn::Document& doc, const ON_3dPoint& c, double r)
{
    ON_NurbsCurve nc;
    ON_Circle(ON_Plane(c, ON_3dVector::ZAxis), r).GetNurbForm(nc);
    return doc.add(nc);
}

dn::ObjectId addLine(dn::Document& doc, const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_NurbsCurve nc;
    ON_LineCurve(a, b).GetNurbForm(nc);
    return doc.add(nc);
}

dn::ObjectId addPolyline(dn::Document& doc, std::vector<ON_3dPoint> pts)
{
    ON_3dPointArray a;
    for (const auto& p : pts) a.Append(p);
    ON_NurbsCurve nc;
    ON_PolylineCurve(a).GetNurbForm(nc);
    return doc.add(nc);
}

// History on for the next command only, as the status bar button does.
void recordNext()
{
    dn::historySettings() = dn::HistorySettings{};
    dn::historySettings().record = true;
}

// The object made last (the highest id).
dn::ObjectId newest(const dn::Document& doc)
{
    dn::ObjectId id = 0;
    for (const auto& o : doc.objects()) id = std::max(id, o.id);
    return id;
}

// Dragging control points of an object by `xf`: one undo step, as the window does.
void dragPoints(dn::Document& doc, dn::ObjectId id, const std::vector<int>& idx, const ON_Xform& xf)
{
    doc.beginUndo("Drag control points");
    auto g = dn::withPointsTransformed(*doc.find(id)->geometry, idx, xf);
    CHECK(g != nullptr);
    if (g) doc.replace(id, *g);
    doc.endUndo();
}

// Moving an object whole: one undo step.
void moveObject(dn::Document& doc, dn::ObjectId id, const ON_3dVector& v)
{
    doc.beginUndo("Move");
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(doc.find(id)->geometry->Duplicate()));
    const ON_Xform xf = ON_Xform::TranslationTransformation(v);
    g->Transform(xf);
    doc.replace(id, *g, &xf);
    doc.endUndo();
}

ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id) { return doc.find(id)->geometry->BoundingBox(); }

bool same(const ON_BoundingBox& a, const ON_BoundingBox& b, double tol = 1e-6)
{
    return a.m_min.DistanceTo(b.m_min) < tol && a.m_max.DistanceTo(b.m_max) < tol;
}

std::string tempPath(const char* name)
{
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

// Three circles lofted with history: the surface.
struct Lofted {
    dn::ObjectId c[3] = {0, 0, 0};
    dn::ObjectId srf = 0;
};
Lofted loftThree(dn::Document& doc, dn::CommandRunner& run)
{
    Lofted l;
    l.c[0] = addCircle(doc, P(0, 0, 0), 5);
    l.c[1] = addCircle(doc, P(0, 0, 5), 5);
    l.c[2] = addCircle(doc, P(0, 0, 10), 5);
    recordNext();
    doc.setSelection({l.c[0], l.c[1], l.c[2]});
    run.typed("Loft");
    run.input(dn::Input::enter());
    l.srf = newest(doc);
    return l;
}

}  // namespace

// 1. Record History on, three circles lofted, a control point of the middle one moved: the surface follows, keeps its ID
// (and colour, name, layer), and one undo puts both back.
TEST(history_loft_follows_point_drag)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const int layer = doc.addLayer({"Skins", ON_Color(10, 20, 30)});
    Lofted l = loftThree(doc, run);
    CHECK(l.srf > l.c[2]);
    CHECK(ON_Brep::Cast(doc.find(l.srf)->geometry.get()) != nullptr);
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    CHECK(dn::isHistoryParent(doc, *doc.find(l.c[1])));
    CHECK(!dn::historySettings().record);  // the button let go after one command
    // Its look, set after it was made, is kept through the update.
    doc.beginUndo("Properties");
    doc.setObjectName(l.srf, "skin");
    doc.setObjectColor(l.srf, ON_Color(200, 0, 0));
    doc.setObjectLayer(l.srf, layer);
    doc.endUndo();
    const ON_UUID uuid = doc.find(l.srf)->uuid;
    const ON_BoundingBox before = boxOf(doc, l.srf);
    const size_t undoBefore = doc.undoCount();
    // The middle circle's first control point pulled outward.
    dragPoints(doc, l.c[1], {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    const ON_BoundingBox after = boxOf(doc, l.srf);
    CHECK(after.m_max.x > before.m_max.x + 1);
    CHECK(doc.find(l.srf) != nullptr);
    CHECK(doc.find(l.srf)->uuid == uuid);
    CHECK(doc.find(l.srf)->name == "skin");
    CHECK(doc.find(l.srf)->color == ON_Color(200, 0, 0));
    CHECK(doc.find(l.srf)->layer == layer);
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    CHECK(doc.undoCount() == undoBefore + 1);  // the drag and the surface's update: one step
    CHECK(doc.undo());
    CHECK(same(boxOf(doc, l.srf), before));
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    CHECK(doc.redo());
    CHECK(same(boxOf(doc, l.srf), after));
}

// 2. ExtrudeCrv with history: the curve changed, the extrusion follows.
TEST(history_extrude_follows_curve)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId c = addLine(doc, P(0, 0), P(10, 0));
    recordNext();
    doc.setSelection({c});
    run.typed("ExtrudeCrv");
    run.input(dn::Input::typed("5"));
    const dn::ObjectId srf = newest(doc);
    CHECK(srf != c && dn::hasHistory(*doc.find(srf)));
    CHECK(std::abs(boxOf(doc, srf).m_max.z - 5) < 1e-6);
    dragPoints(doc, c, {1}, ON_Xform::TranslationTransformation(ON_3dVector(5, 3, 0)));
    const ON_BoundingBox b = boxOf(doc, srf);
    CHECK(std::abs(b.m_max.x - 15) < 1e-6);
    CHECK(std::abs(b.m_max.y - 3) < 1e-6);
    CHECK(std::abs(b.m_max.z - 5) < 1e-6);
    // Moved whole, the extrusion goes with it.
    moveObject(doc, c, ON_3dVector(0, 0, 7));
    CHECK(std::abs(boxOf(doc, srf).m_min.z - 7) < 1e-6);
}

// 3. A child's control point moved on its own: told its history is broken; the parent changed again, the child stays.
TEST(history_child_edited_breaks)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::vector<std::string> said;
    dn::setHistoryMessages([&](const std::string& s) { said.push_back(s); });
    Lofted l = loftThree(doc, run);
    dragPoints(doc, l.srf, {0}, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, -3)));
    CHECK(!dn::hasHistory(*doc.find(l.srf)));
    CHECK(said.size() == 1 && said[0].find("History broken") != std::string::npos);
    const ON_BoundingBox kept = boxOf(doc, l.srf);
    dragPoints(doc, l.c[1], {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    CHECK(same(boxOf(doc, l.srf), kept));
    // Undo of the child's edit gives its history back.
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    // BrokenHistoryWarning=No: broken without a word.
    said.clear();
    run.typed("History");
    run.input(dn::Input::typed("BrokenHistoryWarning=No"));
    run.input(dn::Input::enter());
    CHECK(!dn::historySettings().brokenWarning);
    dragPoints(doc, l.srf, {0}, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, -3)));
    CHECK(!dn::hasHistory(*doc.find(l.srf)));
    CHECK(said.empty());
    dn::setHistoryMessages(nullptr);
    dn::historySettings() = dn::HistorySettings{};
}

// 4. HistoryPurge on the child: the parent changed again, the child stays as it is.
TEST(history_purge_child)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    Lofted l = loftThree(doc, run);
    const ON_BoundingBox kept = boxOf(doc, l.srf);
    const ON_UUID uuid = doc.find(l.srf)->uuid;
    doc.setSelection({l.srf});
    run.typed("HistoryPurge");
    CHECK(!run.active());
    CHECK(!dn::hasHistory(*doc.find(l.srf)));
    CHECK(same(boxOf(doc, l.srf), kept));
    CHECK(doc.find(l.srf)->uuid == uuid);
    dragPoints(doc, l.c[1], {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    CHECK(same(boxOf(doc, l.srf), kept));
    // Purged from a parent: its children lose their history too.
    Lofted m = loftThree(doc, run);
    doc.setSelection({m.c[0]});
    run.typed("HistoryPurge");
    CHECK(!dn::hasHistory(*doc.find(m.srf)));
}

// 5. SelChildren and SelParents select the matching objects; SelObjectsWithHistory the children.
TEST(history_select_children_parents)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    Lofted l = loftThree(doc, run);
    const dn::ObjectId other = addLine(doc, P(20, 0), P(30, 0));
    doc.setSelection({l.c[1]});
    run.typed("SelChildren");
    CHECK(doc.selected() == std::vector<dn::ObjectId>{l.srf});
    run.typed("SelParents");
    CHECK((doc.selected() == std::vector<dn::ObjectId>{l.c[0], l.c[1], l.c[2]}));
    doc.setSelection({other});
    run.typed("SelChildren");
    CHECK(doc.selected().empty());
    doc.clearSelection();
    run.typed("SelObjectsWithHistory");
    CHECK(doc.selected() == std::vector<dn::ObjectId>{l.srf});
    CHECK(dn::implementedCommands().size() > 0);
    for (const char* n : {"History", "HistoryUpdate", "HistoryPurge", "SelObjectsWithHistory", "SelChildren", "SelParents"})
        CHECK(dn::createCommand(n) != nullptr);
}

// 6. Saved and opened again: the history is still there; changing a parent changes the child.
TEST(history_saved_in_3dm)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    Lofted l = loftThree(doc, run);
    const ON_UUID srfId = doc.find(l.srf)->uuid, midId = doc.find(l.c[1])->uuid;
    const std::string path = tempPath("dnurbs_history_test.3dm");
    std::string error;
    CHECK(dn::write3dm(doc, path, &error));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &error));
    const dn::Object* srf = back.findUuid(srfId);
    const dn::Object* mid = back.findUuid(midId);
    CHECK(srf && mid);
    if (!srf || !mid) return;
    CHECK(dn::hasHistory(*srf));
    const dn::ObjectId sid = srf->id, mid2 = mid->id;
    const ON_BoundingBox before = boxOf(back, sid);
    dragPoints(back, mid2, {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    CHECK(boxOf(back, sid).m_max.x > before.m_max.x + 1);
    std::remove(path.c_str());
}

// 7. The parent deleted: the child stays, its history broken.
TEST(history_parent_deleted)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    Lofted l = loftThree(doc, run);
    const ON_BoundingBox kept = boxOf(doc, l.srf);
    doc.setSelection({l.c[1]});
    run.typed("Delete");
    CHECK(doc.find(l.c[1]) == nullptr);
    CHECK(doc.find(l.srf) != nullptr);
    CHECK(same(boxOf(doc, l.srf), kept));
    CHECK(!dn::hasHistory(*doc.find(l.srf)));
    // Another parent changed: nothing follows.
    dragPoints(doc, l.c[0], {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    CHECK(same(boxOf(doc, l.srf), kept));
    // Undo of the delete: parent and history back.
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(doc.find(l.c[1]) != nullptr);
    CHECK(dn::hasHistory(*doc.find(l.srf)));
}

// Without Record History nothing is recorded; Always records every time; the button's one shot lets go.
TEST(history_record_button)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::historySettings() = dn::HistorySettings{};
    const dn::ObjectId a = addLine(doc, P(0, 0), P(10, 0));
    doc.setSelection({a});
    run.typed("ExtrudeCrv");
    run.input(dn::Input::typed("5"));
    CHECK(!dn::hasHistory(*doc.find(newest(doc))));
    dn::historySettings().always = true;
    for (int i = 0; i < 2; ++i) {
        doc.setSelection({a});
        run.typed("ExtrudeCrv");
        run.input(dn::Input::typed("5"));
        CHECK(dn::hasHistory(*doc.find(newest(doc))));
    }
    CHECK(dn::historySettings().always);
    // History Record=No turns Always off too.
    run.typed("History");
    run.input(dn::Input::typed("Record=No"));
    run.input(dn::Input::enter());
    CHECK(!dn::historyRecording());
    run.typed("History");
    run.input(dn::Input::typed("Record=Always"));
    run.input(dn::Input::enter());
    CHECK(dn::historySettings().always);
    dn::historySettings() = dn::HistorySettings{};
    // A command that cannot record leaves the pressed button pressed.
    dn::historySettings().record = true;
    run.typed("Line");
    run.input(dn::Input::picked(P(0, 5)));
    run.input(dn::Input::picked(P(5, 5)));
    CHECK(dn::historySettings().record);
    dn::historySettings() = dn::HistorySettings{};
    CHECK(dn::canRecordHistory("Loft") && dn::historyCommands().size() >= 10);
}

// Update=No: the child waits; HistoryUpdate brings it up to date. Lock=Yes: the child cannot change on its own.
TEST(history_update_off_and_lock)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    Lofted l = loftThree(doc, run);
    const ON_BoundingBox kept = boxOf(doc, l.srf);
    dn::historySettings().update = false;
    dragPoints(doc, l.c[1], {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    CHECK(same(boxOf(doc, l.srf), kept));
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    doc.setSelection({l.srf});
    run.typed("HistoryUpdate");
    CHECK(boxOf(doc, l.srf).m_max.x > kept.m_max.x + 1);
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    CHECK(doc.undoName() == "HistoryUpdate");
    dn::historySettings().update = true;
    std::vector<std::string> said;
    dn::setHistoryMessages([&](const std::string& s) { said.push_back(s); });
    dn::historySettings().lock = true;
    const ON_BoundingBox now = boxOf(doc, l.srf);
    moveObject(doc, l.srf, ON_3dVector(0, 0, -3));
    CHECK(same(boxOf(doc, l.srf), now));
    CHECK(dn::hasHistory(*doc.find(l.srf)));
    CHECK(!said.empty() && said.back().find("locked") != std::string::npos);
    dn::setHistoryMessages(nullptr);
    dn::historySettings() = dn::HistorySettings{};
}

// A parent changed so that the child cannot be made: it stays as it was, history kept, and follows once it can again.
TEST(history_failed_update_keeps_child)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::vector<std::string> said;
    dn::setHistoryMessages([&](const std::string& s) { said.push_back(s); });
    const dn::ObjectId c = addPolyline(doc, {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)});
    recordNext();
    doc.setSelection({c});
    run.typed("PlanarSrf");
    const dn::ObjectId srf = newest(doc);
    CHECK(srf != c && dn::hasHistory(*doc.find(srf)));
    const ON_BoundingBox kept = boxOf(doc, srf);
    // A corner lifted: the outline is no longer flat.
    dragPoints(doc, c, {2}, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 4)));
    CHECK(same(boxOf(doc, srf), kept));
    CHECK(dn::hasHistory(*doc.find(srf)));
    CHECK(!said.empty() && said.back().find("could not be made again") != std::string::npos);
    // Back down, and wider: it follows again.
    dragPoints(doc, c, {2}, ON_Xform::TranslationTransformation(ON_3dVector(5, 0, -4)));
    CHECK(std::abs(boxOf(doc, srf).m_max.x - 15) < 1e-6);
    dn::setHistoryMessages(nullptr);
}

// A copy of a child has no history; a child of a child follows its grandparent.
TEST(history_copies_and_chains)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId c = addCircle(doc, P(0, 0), 5);
    recordNext();
    doc.setSelection({c});
    run.typed("Offset");
    run.input(dn::Input::picked(P(20, 0)));  // outside: a bigger circle
    const dn::ObjectId off = newest(doc);
    CHECK(off != c && dn::hasHistory(*doc.find(off)));
    const double r1 = boxOf(doc, off).m_max.x;
    CHECK(r1 > 5.5);
    // The offset extruded, with history: a chain.
    recordNext();
    doc.setSelection({off});
    run.typed("ExtrudeCrv");
    run.input(dn::Input::typed("3"));
    const dn::ObjectId wall = newest(doc);
    CHECK(dn::hasHistory(*doc.find(wall)));
    // The circle grown: the offset and the wall follow.
    doc.beginUndo("Scale");
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(doc.find(c)->geometry->Duplicate()));
    const ON_Xform xf = ON_Xform::DiagonalTransformation(2.0);
    g->Transform(xf);
    doc.replace(c, *g, &xf);
    doc.endUndo();
    CHECK(boxOf(doc, off).m_max.x > r1 + 4);
    CHECK(std::abs(boxOf(doc, wall).m_max.x - boxOf(doc, off).m_max.x) < 1e-6);
    // A copy of the wall: no history.
    doc.setSelection({wall});
    run.typed("Copy");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(0, 50)));
    run.input(dn::Input::enter());
    const dn::ObjectId copy = newest(doc);
    CHECK(copy != wall);
    CHECK(!dn::hasHistory(*doc.find(copy)));
    CHECK(dn::hasHistory(*doc.find(wall)));
}

// Live while dragging: the children worked out from the dragged geometry, without changing the document.
TEST(history_following_live)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    Lofted l = loftThree(doc, run);
    const ON_BoundingBox kept = boxOf(doc, l.srf);
    auto g = dn::withPointsTransformed(*doc.find(l.c[1])->geometry, {0}, ON_Xform::TranslationTransformation(ON_3dVector(4, 0, 0)));
    auto live = dn::historyFollowing(doc, {{l.c[1], std::shared_ptr<const ON_Geometry>(g.release())}});
    CHECK(live.size() == 1 && live[0].first == l.srf);
    if (live.size() == 1) CHECK(live[0].second->BoundingBox().m_max.x > kept.m_max.x + 1);
    CHECK(same(boxOf(doc, l.srf), kept));
    dn::historySettings().update = false;
    CHECK(dn::historyFollowing(doc, {{l.c[1], doc.find(l.c[1])->geometry}}).empty());
    dn::historySettings() = dn::HistorySettings{};
    // Throttled to ten a second once an update is slow.
    dn::HistoryThrottle t;
    CHECK(t.due(0));
    t.done(0, 5);
    CHECK(t.due(10));
    t.done(10, 60);
    CHECK(!t.due(50));
    CHECK(t.due(110));
}

// The other commands of the first ten record history and follow their parents.
TEST(history_revolve_sweeps_pipe_network_edge)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // Revolve: a profile turned round the z axis.
    const dn::ObjectId prof = addLine(doc, P(5, 0, 0), P(5, 0, 10));
    recordNext();
    doc.setSelection({prof});
    run.typed("Revolve");
    run.input(dn::Input::typed("0,0,0"));
    run.input(dn::Input::typed("0,0,1"));
    run.input(dn::Input::enter());
    const dn::ObjectId rev = newest(doc);
    CHECK(rev != prof && dn::hasHistory(*doc.find(rev)));
    dragPoints(doc, prof, {1}, ON_Xform::TranslationTransformation(ON_3dVector(3, 0, 0)));
    CHECK(std::abs(boxOf(doc, rev).m_max.x - 8) < 1e-3);

    // Sweep1: a circle along a line.
    const dn::ObjectId rail = addLine(doc, P(0, 30, 0), P(0, 30, 20));
    const dn::ObjectId sec = addCircle(doc, P(0, 30, 0), 2);
    recordNext();
    doc.setSelection({rail});
    run.typed("Sweep1");
    doc.setSelection({sec});
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    const dn::ObjectId s1 = newest(doc);
    CHECK(s1 != sec && dn::hasHistory(*doc.find(s1)));
    dragPoints(doc, rail, {1}, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 10)));
    CHECK(std::abs(boxOf(doc, s1).m_max.z - 30) < 1e-2);

    // Sweep2: a line across two rails.
    const dn::ObjectId r1 = addLine(doc, P(50, 0, 0), P(50, 20, 0));
    const dn::ObjectId r2 = addLine(doc, P(60, 0, 0), P(60, 20, 0));
    const dn::ObjectId across = addLine(doc, P(50, 0, 0), P(60, 0, 0));
    recordNext();
    run.typed("Sweep2");
    run.input(dn::Input::pickedCurve(r1, P(50, 5, 0)));
    run.input(dn::Input::pickedCurve(r2, P(60, 5, 0)));
    doc.setSelection({across});
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    const dn::ObjectId s2 = newest(doc);
    CHECK(s2 != across && dn::hasHistory(*doc.find(s2)));
    dragPoints(doc, r2, {1}, ON_Xform::TranslationTransformation(ON_3dVector(5, 0, 0)));
    CHECK(std::abs(boxOf(doc, s2).m_max.x - 65) < 1e-2);

    // Pipe round a line.
    const dn::ObjectId path = addLine(doc, P(100, 0, 0), P(110, 0, 0));
    recordNext();
    doc.setSelection({path});
    run.typed("Pipe");
    run.input(dn::Input::typed("1"));
    run.input(dn::Input::typed("1"));
    run.input(dn::Input::enter());
    const dn::ObjectId pipe = newest(doc);
    CHECK(pipe != path && dn::hasHistory(*doc.find(pipe)));
    dragPoints(doc, path, {1}, ON_Xform::TranslationTransformation(ON_3dVector(10, 0, 0)));
    CHECK(std::abs(boxOf(doc, pipe).m_max.x - 120) < 1e-2);

    // EdgeSrf between two of four lines.
    const dn::ObjectId e0 = addLine(doc, P(200, 0), P(210, 0)), e1 = addLine(doc, P(210, 0), P(210, 10)),
                       e2 = addLine(doc, P(210, 10), P(200, 10)), e3 = addLine(doc, P(200, 10), P(200, 0));
    recordNext();
    doc.setSelection({e0, e2});  // two: the ruled surface between them
    run.typed("EdgeSrf");
    const dn::ObjectId es = newest(doc);
    CHECK(es != e3 && dn::hasHistory(*doc.find(es)));
    dragPoints(doc, e2, {0, 1}, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 4)));
    CHECK(boxOf(doc, es).m_max.z > 3.9);

    // NetworkSrf from a 2 x 2 grid of lines.
    const dn::ObjectId n0 = addLine(doc, P(300, 0), P(310, 0)), n1 = addLine(doc, P(300, 10), P(310, 10)),
                       n2 = addLine(doc, P(300, 0), P(300, 10)), n3 = addLine(doc, P(310, 0), P(310, 10));
    recordNext();
    doc.setSelection({n0, n1, n2, n3});
    run.typed("NetworkSrf");
    const dn::ObjectId ns = newest(doc);
    CHECK(ns != n3 && dn::hasHistory(*doc.find(ns)));
    moveObject(doc, n3, ON_3dVector(5, 0, 0));  // the network does not meet for a moment: the surface waits
    dragPoints(doc, n0, {1}, ON_Xform::TranslationTransformation(ON_3dVector(5, 0, 0)));
    dragPoints(doc, n1, {1}, ON_Xform::TranslationTransformation(ON_3dVector(5, 0, 0)));
    CHECK(boxOf(doc, ns).m_max.x > 314);
}

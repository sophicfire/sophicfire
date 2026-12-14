// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Named selections, named positions, snapshots, notes, linetypes, document text (docs/commands/panels_named.md,
// section 5: rows 1 to 5, the model's side). Row 3's views and row 6 (window layouts) are in test_viewport.cpp and
// test_layers_panel.cpp.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/LayerNames.h"
#include "core/Linetypes.h"
#include "core/NamedItems.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::string scratch(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_panels_named";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

ON_3dPoint startOf(const dn::Document& d, dn::ObjectId id)
{
    return ON_Curve::Cast(d.find(id)->geometry.get())->PointAtStart();
}

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
};
}  // namespace

TEST(panels_named_1_named_selection)
{
    dn::Document d;
    const dn::ObjectId a = d.add(ON_LineCurve(P(0, 0), P(0, 0, 3)));
    const dn::ObjectId b = d.add(ON_LineCurve(P(5, 0), P(5, 0, 3)));
    const dn::ObjectId c = d.add(ON_LineCurve(P(10, 0), P(10, 0, 3)));
    const dn::ObjectId other = d.add(ON_LineCurve(P(0, 5), P(10, 5)));
    const size_t undoBefore = d.undoCount();
    std::string why;
    CHECK(!dn::saveNamedSelection(d, "柱子", {}, &why) && !why.empty());
    CHECK(dn::saveNamedSelection(d, "柱子", {a, b, c}));
    CHECK(d.undoCount() == undoBefore);  // saving is no undo step
    d.clearSelection();
    d.select(other);
    const int i = dn::namedSelectionIndex(d, "柱子");
    CHECK(i == 0);
    int missing = -1;
    CHECK(dn::selectNamedSelection(d, i, false, &missing) == 3 && missing == 0);
    CHECK(d.isSelected(a) && d.isSelected(b) && d.isSelected(c) && !d.isSelected(other));
    // Add: to the selection.
    d.setSelection({other});
    CHECK(dn::selectNamedSelection(d, i, true) == 4);
    // A deleted one is skipped and counted.
    d.remove(b);
    d.clearSelection();
    CHECK(dn::selectNamedSelection(d, i, false, &missing) == 2 && missing == 1);
    // Hidden ones are there but not picked.
    d.setState(c, true, false);
    int off = 0;
    CHECK(dn::namedSelectionObjects(d, i, &missing, &off).size() == 1 && off == 1 && missing == 1);
    // Rename, update (same name replaces), delete; any case finds it.
    CHECK(dn::renameNamedItem(d, 0, i, "Columns"));
    CHECK(dn::namedSelectionIndex(d, "columns") == 0);
    CHECK(dn::saveNamedSelection(d, "COLUMNS", {other}) && d.named().selections.size() == 1 &&
          d.named().selections[0].objects.size() == 1);
    CHECK(dn::saveNamedSelection(d, "Second", {a}));
    CHECK(!dn::renameNamedItem(d, 0, 1, "columns", &why));
    CHECK(dn::deleteNamedItem(d, 0, 0) && d.named().selections.size() == 1 && d.named().selections[0].name == "Second");
    CHECK(dn::nextFreeName({"Selection 01"}, "Selection") == "Selection 02");
}

TEST(panels_named_1_named_selection_file)
{
    dn::Document d;
    const dn::ObjectId a = d.add(ON_LineCurve(P(0, 0), P(0, 0, 3)));
    const dn::ObjectId b = d.add(ON_LineCurve(P(5, 0), P(5, 0, 3)));
    d.add(ON_LineCurve(P(0, 5), P(10, 5)));
    CHECK(dn::saveNamedSelection(d, "柱子\ttab", {a, b}));
    const std::string path = scratch("named_selection.3dm");
    CHECK(dn::write3dm(d, path));
    dn::Document e;
    CHECK(dn::read3dm(e, path));
    CHECK(e.named().selections.size() == 1 && e.named().selections[0].name == "柱子\ttab");
    CHECK(dn::selectNamedSelection(e, 0, false) == 2);
}

TEST(panels_named_2_named_position)
{
    Run r;
    // A door: a rectangle standing on the x axis, hinged at the origin.
    ON_Polyline door;
    for (const ON_3dPoint& p : {P(0, 0), P(9, 0), P(9, 0, 20), P(0, 0, 20), P(0, 0)}) door.Append(p);
    const dn::ObjectId id = r.doc.add(ON_PolylineCurve(door));
    r.doc.setSelection({id});
    CHECK(dn::saveNamedPosition(r.doc, "开", {id}));
    const size_t steps = r.doc.undoCount();
    // Moved and turned with commands.
    r.run.typed("Rotate");
    r.run.typed("0,0,0");
    r.run.typed("90");
    CHECK(!r.run.active());
    r.doc.setSelection({id});
    r.run.typed("Move");
    r.run.typed("0,0,0");
    r.run.typed("30,0,0");
    CHECK(!r.run.active());
    const ON_Curve* moved = ON_Curve::Cast(r.doc.find(id)->geometry.get());
    CHECK(moved->PointAt(moved->Domain().ParameterAt(0.25)).DistanceTo(P(9, 0)) > 1);
    CHECK(startOf(r.doc, id).DistanceTo(P(30, 0)) < 1e-9);
    const size_t afterMoves = r.doc.undoCount();
    CHECK(afterMoves == steps + 2);
    int missing = -1;
    CHECK(dn::restoreNamedPosition(r.doc, dn::namedPositionIndex(r.doc, "开"), &missing) == 1 && missing == 0);
    CHECK(r.doc.undoCount() == afterMoves + 1);  // one undo step
    CHECK(r.doc.undoName() == "NamedPosition");
    // Every corner back where it was.
    const ON_Curve* back = ON_Curve::Cast(r.doc.find(id)->geometry.get());
    const ON_PolylineCurve* pl = ON_PolylineCurve::Cast(back);
    CHECK(pl && pl->PointCount() == 5);
    for (int k = 0; pl && k < 5; ++k) CHECK(pl->m_pline[k].DistanceTo(door[k]) < 1e-9);
    // Undo: back to the moved place.
    CHECK(r.doc.undo());
    CHECK(startOf(r.doc, id).DistanceTo(P(30, 0)) < 1e-9);
    CHECK(r.doc.redo());
    CHECK(startOf(r.doc, id).DistanceTo(P(0, 0)) < 1e-9);
    // Saved in the file; restoring after opening works by the objects' ids.
    const std::string path = scratch("named_position.3dm");
    CHECK(dn::write3dm(r.doc, path));
    dn::Document e;
    CHECK(dn::read3dm(e, path));
    CHECK(e.named().positions.size() == 1 && e.named().positions[0].name == "开");
    const dn::ObjectId eid = e.objects().front().id;
    ON_Xform xf = ON_Xform::TranslationTransformation(5, 5, 0);
    std::unique_ptr<ON_Geometry> g(e.find(eid)->geometry->Duplicate());
    g->Transform(xf);
    e.replace(eid, *g, &xf);
    CHECK(dn::restoreNamedPosition(e, 0) == 1);
    CHECK(startOf(e, eid).DistanceTo(P(0, 0)) < 1e-9);
    // A deleted object is skipped and counted.
    r.doc.remove(id);
    CHECK(dn::restoreNamedPosition(r.doc, 0, &missing) == 0 && missing == 1);
}

TEST(panels_named_3_snapshot_layers)
{
    dn::Document d;
    const int walls = d.addLayer({"Walls", ON_Color::Black});
    const int roof = d.addLayer({"Roof", ON_Color::Black});
    const dn::ObjectId box = d.add(ON_LineCurve(P(0, 0), P(1, 0)), walls);
    // Two layers off, saved.
    for (int l : {walls, roof}) {
        dn::Layer x = d.layers()[size_t(l)];
        x.visible = false;
        CHECK(d.setLayer(l, x));
    }
    dn::SnapshotParts parts;  // layers, views, positions and display modes by default
    CHECK(parts.layers && parts.views && parts.positions && parts.display && !parts.selection);
    dn::Snapshot s = dn::captureSnapshot(d, "汇报", parts);
    // The window's part (views, display modes): kept with it.
    ON_3dmView v;
    v.m_vp = ON_Viewport::DefaultTopViewYUp;
    s.views = {v, v, v, v};
    s.displayModes = {"Wireframe", "Shaded", "Wireframe", "Wireframe"};
    d.named().snapshots.push_back(s);
    // Changed back, and the box moved.
    for (int l : {walls, roof}) {
        dn::Layer x = d.layers()[size_t(l)];
        x.visible = true;
        CHECK(d.setLayer(l, x));
    }
    ON_Xform xf = ON_Xform::TranslationTransformation(3, 0, 0);
    std::unique_ptr<ON_Geometry> g(d.find(box)->geometry->Duplicate());
    g->Transform(xf);
    d.replace(box, *g, &xf);
    const size_t steps = d.undoCount();
    int missing = -1;
    CHECK(dn::restoreSnapshotModel(d, d.named().snapshots[0], &missing) && missing == 0);
    CHECK(!d.layers()[size_t(walls)].visible && !d.layers()[size_t(roof)].visible);
    CHECK(startOf(d, box).DistanceTo(P(0, 0)) < 1e-9);
    CHECK(d.undoCount() == steps + 1 && d.undoName() == "Snapshot");
    CHECK(d.undo());
    CHECK(d.layers()[size_t(walls)].visible && startOf(d, box).DistanceTo(P(3, 0)) < 1e-9);
    // A snapshot that turns the current layer off: another becomes current.
    d.setCurrentLayer(walls);
    CHECK(dn::restoreSnapshotModel(d, d.named().snapshots[0]));
    CHECK(d.currentLayer() != walls && d.layers()[size_t(d.currentLayer())].visible);
    // Parts left out are not touched.
    dn::Snapshot onlyLayers = dn::captureSnapshot(d, "x", {true, false, false, false, false});
    CHECK(onlyLayers.places.empty());
    // In the file, with the views and display modes.
    const std::string path = scratch("snapshot.3dm");
    CHECK(dn::write3dm(d, path));
    dn::Document e;
    CHECK(dn::read3dm(e, path));
    CHECK(e.named().snapshots.size() == 1);
    const dn::Snapshot& r = e.named().snapshots[0];
    CHECK(r.name == "汇报" && r.layers.size() == s.layers.size() && r.views.size() == 4 && r.displayModes.size() == 4 &&
          r.displayModes[1] == "Shaded" && r.places.size() == 1 && r.parts.display && !r.parts.selection);
    CHECK(r.views[0].m_vp.CameraDirection().IsParallelTo(ON_3dVector(0, 0, -1)) == 1);
    // A snapshot whose object is gone: skipped, counted.
    d.remove(box);
    CHECK(dn::restoreSnapshotModel(d, s, &missing) && missing == 1);
}

TEST(panels_named_4_notes)
{
    dn::Document d;
    d.named().notes.text = "第一行说明\nSecond line: 5 mm";
    d.named().notes.showOnOpen = true;
    const std::string path = scratch("notes.3dm");
    CHECK(dn::write3dm(d, path));
    // What Rhino reads: the file's own notes.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    const ON_String n(model.m_properties.m_Notes.m_notes);
    CHECK(std::string(static_cast<const char*>(n)) == "第一行说明\nSecond line: 5 mm");
    CHECK(model.m_properties.m_Notes.m_bVisible);
    dn::Document e;
    CHECK(dn::read3dm(e, path));
    CHECK(e.named().notes.text == d.named().notes.text && e.named().notes.showOnOpen);
    // A new document has none.
    e.reset({}, 0);
    CHECK(e.named().notes.text.empty());
}

TEST(panels_named_5_linetype)
{
    dn::Document d;
    std::vector<double> segs;
    CHECK(!dn::parseLinetypeSegments("", segs) && !dn::parseLinetypeSegments("5 x", segs) && !dn::parseLinetypeSegments("0 2", segs));
    CHECK(dn::parseLinetypeSegments("5,-2", segs) && segs == std::vector<double>({5, 2}));
    std::string why;
    CHECK(dn::addLinetype(d, "Dashed", segs, &why) < 0 && !why.empty());  // a standard one has that name
    const int lt = dn::addLinetype(d, "虚线 5-2", segs);
    CHECK(lt == int(d.linetypes().size()) - 1);
    CHECK(d.undoName() == "Linetypes");
    CHECK(dn::linetypeSegmentsText(d.linetypes()[size_t(lt)]) == "5 -2");
    const dn::ObjectId line = d.add(ON_LineCurve(P(0, 0), P(10, 0)));
    CHECK(d.setObjectLinetype(line, lt));
    const ON_Linetype* eff = d.effectiveLinetype(*d.find(line));
    CHECK(eff && !dn::isSolid(dn::screenPattern(*eff)));  // drawn dashed
    const dn::ScreenPattern pat = dn::screenPattern(*eff);
    CHECK(std::abs(pat[0] / pat[1] - 2.5f) < 1e-3f);  // 5 on, 2 off
    // In use: cannot be deleted.
    CHECK(!dn::deleteLinetype(d, lt, &why) && dn::linetypeUses(d, lt) == 1);
    d.named().linetypeScale = 2;
    const std::string path = scratch("linetype.3dm");
    CHECK(dn::write3dm(d, path));
    dn::Document e;
    CHECK(dn::read3dm(e, path));
    const dn::Object& o = e.objects().front();
    CHECK(o.linetype >= 0);
    const ON_String name(e.linetypes()[size_t(o.linetype)].Name());
    CHECK(std::string(static_cast<const char*>(name)) == "虚线 5-2");
    CHECK(dn::linetypeSegmentsText(e.linetypes()[size_t(o.linetype)]) == "5 -2");
    CHECK(e.named().linetypeScale == 2);
    // Rename, change, delete (unused) with the others following.
    CHECK(dn::renameLinetype(d, lt, "Dash 5-2"));
    CHECK(!dn::renameLinetype(d, lt, "hidden", &why));
    CHECK(dn::setLinetypeSegments(d, lt, {4, 1}) && dn::linetypeSegmentsText(d.linetypes()[size_t(lt)]) == "4 -1");
    CHECK(d.undo());
    CHECK(dn::linetypeSegmentsText(d.linetypes()[size_t(lt)]) == "5 -2");
    const int hidden = d.linetypeIndex(L"Hidden");
    CHECK(hidden >= 0 && hidden < lt && dn::linetypeUses(d, hidden) == 0);
    const size_t before = d.linetypes().size();
    CHECK(dn::deleteLinetype(d, hidden));
    CHECK(d.linetypes().size() == before - 1 && d.find(line)->linetype == lt - 1);
    const ON_String still(d.linetypes()[size_t(lt - 1)].Name());
    CHECK(std::string(static_cast<const char*>(still)) == "Dash 5-2");
}

TEST(panels_named_document_text)
{
    dn::Document d;
    dn::setDocumentText(d, "Project", "Tower A");
    dn::setDocumentText(d, "Scale", "1:50");
    dn::setDocumentText(d, "Scale", "1:100");
    CHECK(d.named().documentText.size() == 2 && dn::documentTextValue(d, "Scale") == "1:100");
    CHECK(dn::expandDocumentText(d, "%<DocumentText(\"Project\")>% at %<documenttext(\"Scale\")>%") == "Tower A at 1:100");
    CHECK(dn::expandDocumentText(d, "x %<DocumentText(\"Nope\")>% %<Area(\"id\")>%") == "x #### %<Area(\"id\")>%");
    const std::string path = scratch("document_text.3dm");
    CHECK(dn::write3dm(d, path));
    // Rhino's own document text: plain document user strings.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    ON_wString v;
    CHECK(model.GetDocumentUserString(L"Project", v) && v == L"Tower A");
    dn::Document e;
    CHECK(dn::read3dm(e, path));
    CHECK(e.named().documentText.size() == 2 && dn::documentTextValue(e, "Project") == "Tower A");
    dn::setDocumentText(e, "Project", "");
    CHECK(e.named().documentText.size() == 1);
}

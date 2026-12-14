// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DisableOsnap, ShowOsnap, ProjectOsnap, SmartTrack, SnapToLocked, SnapToMeshObject, SnapToSubDObject
// (docs/commands/osnap_more.md, section 5), with a top-view projection as in test_snap.cpp.
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/SketchInfer.h"
#include "core/Snap.h"
#include "core/SubD.h"
#include "testing.h"

namespace {
// Top view at 10 px per unit, origin at (100,100), screen y pointing down.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint screen(double x, double y) { return top(ON_3dPoint(x, y, 0)); }

// The switches as the window has them, for a test: reset first and after.
struct Modes {
    Modes() { dn::snapModes() = {}; }
    ~Modes() { dn::snapModes() = {}; }
    dn::SnapSettings settings() const
    {
        dn::SnapSettings s;
        dn::applySnapModes(s);
        return s;
    }
};

// Runs a command by name (with its options), returning what it said.
std::string run(dn::Document& doc, const std::string& name, const std::string& args = {})
{
    dn::CommandRunner r(doc);
    std::string said;
    r.onMessage([&](const std::string& m) { said += m; });
    if (args.empty()) r.typed(name);
    else r.start(name, args);
    return said;
}
}  // namespace

TEST(osnap_more_1_disable_osnap_pauses_and_restores)
{
    Modes m;
    {
        dn::Document empty;  // not an undo step
        run(empty, "DisableOsnap");
        CHECK(dn::snapModes().suspended && !empty.canUndo());
        run(empty, "DisableOsnap");
        CHECK(!dn::snapModes().suspended);
    }
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    const ON_2dPoint at = screen(10, 0) + ON_2dVector(3, 2);
    CHECK(dn::findSnap(doc, top, at, m.settings()).kind == dn::SnapKind::End);
    run(doc, "DisableOsnap");
    CHECK(dn::snapModes().suspended);
    dn::SnapSettings s = m.settings();
    CHECK(s.on.count(dn::SnapKind::End) == 1);  // the ticks stay
    CHECK(!dn::findSnap(doc, top, at, s));
    run(doc, "DisableOsnap");
    const auto r = dn::findSnap(doc, top, at, m.settings());
    CHECK(r.kind == dn::SnapKind::End && r.point == ON_3dPoint(10, 0, 0));
    // Typed On / Off set it rather than toggle.
    run(doc, "DisableOsnap", "On");
    run(doc, "DisableOsnap", "On");
    CHECK(dn::snapModes().suspended);
    run(doc, "DisableOsnap", "Off");
    CHECK(!dn::snapModes().suspended);
}

TEST(osnap_more_2_project_osnap_onto_cplane)
{
    Modes m;
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 5), ON_3dPoint(10, 0, 5)));
    const ON_2dPoint at = screen(10, 0) + ON_2dVector(2, 2);
    CHECK(dn::findSnap(doc, top, at, m.settings()).point == ON_3dPoint(10, 0, 5));
    const std::string said = run(doc, "ProjectOsnap");
    CHECK(said.find("Project") != std::string::npos);
    const auto r = dn::findSnap(doc, top, at, m.settings());
    CHECK(r.kind == dn::SnapKind::End);
    CHECK(r.point == ON_3dPoint(10, 0, 0));
    // Onto the view's construction plane (a raised one).
    dn::SnapSettings s = m.settings();
    s.plane = ON_Plane(ON_3dPoint(0, 0, 2), ON_3dVector::ZAxis);
    CHECK(dn::findSnap(doc, top, at, s).point == ON_3dPoint(10, 0, 2));
}

TEST(osnap_more_3_smart_track_horizontal_guide)
{
    Modes m;
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(-5, -5, 0), ON_3dPoint(0, 0, 0)));
    run(doc, "SmartTrack");
    CHECK(dn::snapModes().smartTrack);
    // Resting on the end at (0,0): remembered only after the pause.
    dn::SmartTracker t;
    const auto snap = dn::findSnap(doc, top, screen(0, 0) + ON_2dVector(1, 1), m.settings());
    CHECK(snap.kind == dn::SnapKind::End && snap.point == ON_3dPoint(0, 0, 0));
    const dn::TrackPoint tp{snap.point, dn::curveDirectionsAt(doc, snap.point)};
    CHECK(tp.along.size() == 1 && std::abs(tp.along[0].x) > 0.7 && std::abs(tp.along[0].y) > 0.7);  // the line's extension past its end
    CHECK(!t.hover(tp, 0));
    CHECK(!t.hover(tp, 200));
    CHECK(t.points().empty());
    CHECK(t.hover(tp, 200 + dn::SmartTracker::kDwellMs));
    CHECK(t.points().size() == 1);
    t.hover(std::nullopt, 1000);
    // Then near (10, 5) at y ~ 0: on the horizontal through (0,0).
    dn::TrackQuery q;
    q.cursor = ON_3dPoint(10, 0.3, 0);
    q.pixelSize = [](const ON_3dPoint&) { return 0.1; };  // as the top view above
    const dn::TrackResult r = dn::smartTrack(t.points(), q);
    CHECK(r && std::abs(r.point.y) < 1e-12 && std::abs(r.point.x - 10) < 1e-9);
    CHECK(r.axes.size() == 1 && r.axes[0] == 0);
    // Far from every guide: nothing.
    q.cursor = ON_3dPoint(10, 5, 0);
    CHECK(!dn::smartTrack(t.points(), q));
    // A second point at (8, 6): where its vertical meets the first one's horizontal.
    dn::SmartTracker t2 = t;
    const dn::TrackPoint second{ON_3dPoint(8, 6, 0), {}};
    t2.hover(second, 2000);
    t2.hover(second, 2000 + dn::SmartTracker::kDwellMs);
    CHECK(t2.points().size() == 2);
    q.cursor = ON_3dPoint(8.4, 0.4, 0);
    const dn::TrackResult x = dn::smartTrack(t2.points(), q);
    CHECK(x && x.point.DistanceTo(ON_3dPoint(8, 0, 0)) < 1e-9 && x.guides.size() == 2);
    // Along the extension of the line past (0,0).
    q.cursor = ON_3dPoint(3.2, 2.9, 0);
    const dn::TrackResult e = dn::smartTrack(t.points(), q);
    CHECK(e && e.axes.size() == 1 && e.axes[0] == 2 && std::abs(e.point.x - e.point.y) < 1e-9);
    // Resting on a remembered point again forgets it.
    t.hover(tp, 3000);
    CHECK(t.hover(tp, 3000 + dn::SmartTracker::kDwellMs));
    CHECK(t.points().empty());
    // The cue: one dashed guide and a white dot.
    dn::Preview pv;
    dn::addTrackCue(pv, t2.points(), x);
    CHECK(pv.sketch && pv.sketch->lines.size() == 2 && pv.sketch->marks.size() == 2);
}

TEST(osnap_more_4_snap_to_locked)
{
    Modes m;
    dn::Document doc;
    const dn::ObjectId id = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    doc.setState(id, false, true);
    const ON_2dPoint at = screen(10, 0) + ON_2dVector(2, 2);
    CHECK(dn::snapModes().locked);  // on at first (the user, 2026-12-07)
    CHECK(dn::findSnap(doc, top, at, m.settings()).point == ON_3dPoint(10, 0, 0));
    run(doc, "SnapToLocked");
    CHECK(!dn::findSnap(doc, top, at, m.settings()));
    run(doc, "SnapToLocked");
    CHECK(dn::findSnap(doc, top, at, m.settings()).point == ON_3dPoint(10, 0, 0));
    // On a locked layer, the same: off, not snapped to.
    run(doc, "SnapToLocked");
    doc.setState(id, false, false);
    dn::Layer l;
    l.name = "Locked";
    l.locked = true;
    const int li = doc.addLayer(l);
    doc.setObjectLayer(id, li);
    CHECK(!dn::findSnap(doc, top, at, m.settings()));
}

TEST(osnap_more_5_snap_to_mesh_and_subd)
{
    Modes m;
    dn::Document doc;
    ON_Mesh mesh;
    mesh.m_V.Append(ON_3fPoint(0, 0, 0));
    mesh.m_V.Append(ON_3fPoint(4, 0, 0));
    mesh.m_V.Append(ON_3fPoint(4, 4, 0));
    mesh.m_F.AppendNew();
    mesh.SetTriangle(0, 0, 1, 2);
    mesh.ComputeVertexNormals();
    doc.add(mesh);
    dn::SnapSettings s = m.settings();
    s.on = {dn::SnapKind::Vertex};
    const ON_2dPoint at = screen(4, 4) + ON_2dVector(2, 1);
    CHECK(dn::findSnap(doc, top, at, s).point == ON_3dPoint(4, 4, 0));
    run(doc, "SnapToMeshObject");
    CHECK(!dn::snapModes().mesh);
    dn::applySnapModes(s);
    CHECK(!dn::findSnap(doc, top, at, s));

    // A SubD's control points are Ends of its control net; SnapToSubDObject off: none.
    dn::Document d2;
    ON_Mesh quad;
    for (auto [x, y] : {std::pair{20.0, 0.0}, {30.0, 0.0}, {30.0, 10.0}, {20.0, 10.0}}) quad.m_V.Append(ON_3fPoint(float(x), float(y), 0));
    quad.m_F.AppendNew();
    quad.SetQuad(0, 0, 1, 2, 3);
    auto sd = dn::subdFromMesh(quad, false);
    CHECK(sd != nullptr);
    if (!sd) return;
    d2.add(*sd);
    const ON_2dPoint corner = screen(30, 10) + ON_2dVector(2, 2);
    const auto r = dn::findSnap(d2, top, corner, m.settings());
    CHECK(r.kind == dn::SnapKind::End && r.point.DistanceTo(ON_3dPoint(30, 10, 0)) < 1e-9);
    run(d2, "SnapToSubDObject");
    const auto none = dn::findSnap(d2, top, corner, m.settings());
    CHECK(!none);
}

TEST(osnap_more_6_switches_kept_when_reopened)
{
    Modes m;
    dn::Document doc;
    run(doc, "SmartTrack");
    run(doc, "ProjectOsnap");
    run(doc, "SnapToLocked");
    run(doc, "SnapToSubDObject");
    run(doc, "ShowOsnap");
    // The window saves the text when they change; a new start reads it back into fresh switches.
    int saved = 0;
    dn::onSnapModesChanged() = [&] { ++saved; };
    run(doc, "DisableOsnap");
    dn::onSnapModesChanged() = nullptr;
    CHECK(saved == 1);
    const std::string kept = dn::snapModesText(dn::snapModes());
    dn::SnapModes reopened;
    CHECK(dn::readSnapModes(kept, reopened));
    CHECK(reopened == dn::snapModes());
    CHECK(reopened.smartTrack && reopened.project && !reopened.locked && !reopened.subd && !reopened.showBar &&
          reopened.suspended && reopened.mesh);
    dn::SnapModes junk;
    CHECK(!dn::readSnapModes("nothing here", junk));
    CHECK(junk == dn::SnapModes{});
    CHECK(dn::isSnapToggle("'SmartTrack") && dn::isSnapToggle("snaptolocked") && !dn::isSnapToggle("Line"));
}

// The user (2026-11-16): SmartTrack gave no extension along a polyline. Every corner of a polyline (open or closed, a
// Rectangle's too) carries both its segments' extensions; a box's corner its three edges'; and the cursor is drawn to a
// polyline segment's extension past its corner.
TEST(osnap_more_smarttrack_polyline_extensions)
{
    dn::Document doc;
    ON_Polyline pl;
    for (const auto& q : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(20, 0, 0)}) pl.Append(q);
    doc.add(ON_PolylineCurve(pl));
    auto corner = dn::curveDirectionsAt(doc, ON_3dPoint(10, 10, 0));
    CHECK(corner.size() == 2);
    ON_Polyline sq;
    for (const auto& q : {ON_3dPoint(40, 0, 0), ON_3dPoint(50, 0, 0), ON_3dPoint(50, 10, 0), ON_3dPoint(40, 10, 0), ON_3dPoint(40, 0, 0)}) sq.Append(q);
    doc.add(ON_PolylineCurve(sq));
    CHECK(dn::curveDirectionsAt(doc, ON_3dPoint(40, 0, 0)).size() == 2);  // the seam corner of a closed one too
    ON_3dPoint c[8] = {ON_3dPoint(100, 0, 0), ON_3dPoint(110, 0, 0), ON_3dPoint(110, 10, 0), ON_3dPoint(100, 10, 0),
                       ON_3dPoint(100, 0, 10), ON_3dPoint(110, 0, 10), ON_3dPoint(110, 10, 10), ON_3dPoint(100, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    doc.add(*box);
    CHECK(dn::curveDirectionsAt(doc, ON_3dPoint(100, 0, 0)).size() == 3);
    // The corner (10,10) remembered: near (15.2, 14.9) the cursor goes onto the first segment's extension, (15, 15).
    std::vector<dn::TrackPoint> tracked{{ON_3dPoint(10, 10, 0), corner}};
    dn::TrackQuery q;
    q.cursor = ON_3dPoint(15.2, 14.9, 0);
    q.pixelSize = [](const ON_3dPoint&) { return 0.05; };
    const auto r = dn::smartTrack(tracked, q);
    CHECK(r && std::abs(r.point.x - r.point.y) < 1e-9);
}

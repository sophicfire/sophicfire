// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Hide, Show, ShowSelected, HideSwap, Isolate, Unisolate, Lock, Unlock, UnlockSelected
// (docs/commands/hide_lock.md).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Framing.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// Top view: 10 pixels per unit, origin at (100, 100), y up.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint at(double x, double y) { return top(P(x, y)); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId a = 0, b = 0, c = 0;  // three squares (closed polylines) side by side
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        a = square(0);
        b = square(10);
        c = square(20);
    }
    dn::ObjectId square(double x)
    {
        ON_Polyline pl;
        for (const auto& p : {P(x, 0), P(x + 5, 0), P(x + 5, 5), P(x, 5), P(x, 0)}) pl.Append(p);
        return doc.add(ON_PolylineCurve(pl));
    }
    const dn::Object& obj(dn::ObjectId id) const { return *doc.find(id); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};
dn::SnapSettings endOnly()
{
    dn::SnapSettings s;
    s.on = {dn::SnapKind::End};
    return s;
}
}  // namespace

TEST(hide_1_hidden_objects_are_gone)
{
    Session s;
    s.doc.setSelection({s.a});
    s.type({"Hide"});
    CHECK(s.obj(s.a).hidden && !s.doc.isVisible(s.obj(s.a)) && s.doc.selected().empty());
    // Not picked, not in a box, not snapped to, not zoomed to.
    CHECK(dn::pickNearest(s.doc, top, at(0, 2.5), 6) == 0);
    const auto box = dn::pickInRect(s.doc, top, at(-1, 6), at(30, -1), false);
    CHECK(box.size() == 2 && std::find(box.begin(), box.end(), s.a) == box.end());
    CHECK(!dn::findSnap(s.doc, top, at(0, 0), endOnly()));
    CHECK(std::abs(dn::zoomBox(s.doc, false).m_min.x - 10) < 1e-9);
    // SelAll does not take it.
    s.type({"SelAll"});
    CHECK(s.doc.selected().size() == 2);
}

TEST(hide_2_3_show_and_show_selected)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Hide"});
    s.doc.clearSelection();
    s.type({"Show"});
    CHECK(!s.obj(s.a).hidden && !s.obj(s.b).hidden && s.doc.selected().size() == 2);  // shown and selected
    s.type({"Hide"});
    s.doc.clearSelection();
    // ShowSelected: the hidden ones can be picked (and only they); pick one, Enter.
    s.type({"ShowSelected"});
    CHECK(s.run.active() && s.doc.isVisible(s.obj(s.a)) && s.doc.isSelectable(s.obj(s.a)) && !s.doc.isSelectable(s.obj(s.c)));
    s.doc.select(s.b);
    s.type({""});
    CHECK(!s.run.active() && s.obj(s.a).hidden && !s.obj(s.b).hidden && s.doc.isSelected(s.b));
    CHECK(!s.doc.isVisible(s.obj(s.a)));  // back to normal
    // Escape out of it: everything as it was.
    s.type({"ShowSelected"});
    s.run.input(dn::Input::escape());
    CHECK(!s.doc.isVisible(s.obj(s.a)) && s.doc.reveal() == dn::Document::Reveal::None);
}

TEST(hide_4_swap_and_isolate)
{
    Session s;
    s.doc.setSelection({s.a});
    s.type({"Hide"});
    s.type({"HideSwap"});
    CHECK(!s.obj(s.a).hidden && s.obj(s.b).hidden && s.obj(s.c).hidden);
    s.type({"Show"});
    s.doc.setSelection({s.b});
    s.type({"Isolate"});
    CHECK(s.obj(s.a).hidden && !s.obj(s.b).hidden && s.obj(s.c).hidden);
    s.type({"Unisolate"});
    CHECK(!s.obj(s.a).hidden && !s.obj(s.c).hidden);
}

TEST(lock_5_locked_objects_are_seen_and_snapped_not_picked)
{
    Session s;
    s.doc.setSelection({s.a});
    s.type({"Lock"});
    CHECK(s.obj(s.a).locked && s.doc.isVisible(s.obj(s.a)) && s.doc.selected().empty());
    CHECK(dn::pickNearest(s.doc, top, at(0, 2.5), 6) == 0);
    // Snapped to with SnapToLocked on, the default again since 2026-12-07 (the user: locked objects stay snappable,
    // only not selectable); with it off, not.
    CHECK(dn::findSnap(s.doc, top, at(0.1, 0.1), endOnly()).point.DistanceTo(P(0, 0)) < 1e-9);
    dn::SnapSettings unlocked = endOnly();
    unlocked.lockedObjects = false;
    CHECK(!dn::findSnap(s.doc, top, at(0.1, 0.1), unlocked));
    // Move and Delete cannot reach it (it cannot be selected).
    s.doc.select(s.a);
    CHECK(!s.doc.isSelected(s.a));
    s.type({"SelAll", "Delete"});
    CHECK(s.doc.objects().size() == 1 && s.doc.find(s.a));
    // Still counted by ZoomExtents.
    CHECK(std::abs(dn::zoomBox(s.doc, false).m_min.x) < 1e-9);
}

TEST(lock_6_unlock_and_unlock_selected)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Lock"});
    s.type({"UnlockSelected"});
    CHECK(s.run.active() && s.doc.isSelectable(s.obj(s.a)) && !s.doc.isSelectable(s.obj(s.c)));
    s.doc.select(s.a);
    s.type({""});
    CHECK(!s.obj(s.a).locked && s.obj(s.b).locked && s.doc.isSelected(s.a));
    s.type({"Unlock"});
    CHECK(!s.obj(s.b).locked && s.doc.isSelected(s.b));
}

TEST(hide_7_undo_each_step)
{
    Session s;
    s.doc.setSelection({s.a});
    s.type({"Hide"});
    s.type({"Undo"});
    CHECK(!s.obj(s.a).hidden);
    s.doc.setSelection({s.b});
    s.type({"Lock"});
    s.type({"Undo"});
    CHECK(!s.obj(s.b).locked);
    s.type({"Redo"});
    CHECK(s.obj(s.b).locked);
}

TEST(hide_8_saved_and_reopened)
{
    Session s;
    s.doc.setSelection({s.a});
    s.type({"Hide"});
    s.doc.setSelection({s.b});
    s.type({"Lock"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_hide.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path) && back.objects().size() == 3);
    int hidden = 0, locked = 0;
    for (const auto& o : back.objects()) hidden += o.hidden, locked += o.locked;
    CHECK(hidden == 1 && locked == 1 && !back.canUndo());
    std::filesystem::remove(path);
}

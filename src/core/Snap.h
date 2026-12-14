// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Object snaps: while a command waits for a point, the cursor is drawn to exact points on curves.
// Works on screen distances through a projection, like picking. See docs/commands/osnap.md.

#include <functional>
#include <optional>
#include <string>
#include <set>

#include "core/Picking.h"

namespace dn {

// Track (after Project, outside the osnap row's End..Project): a point on a SmartTrack guide (docs/commands/osnap_more.md).
// OnCrv, OnSrf, OnPolysrf (after Track, card B-A, docs/commands/buttons_finish.md): the persistent ones of the one-shot
// snaps of that name, ticked from the Object Snap toolbar's right clicks; with nothing else to snap to, the point goes on
// the curve (or surface edge) near the cursor, or on the surface (polysurface) under it. The window finds them.
enum class SnapKind { None, End, Near, Point, Mid, Cen, Int, Perp, Tan, Quad, Knot, Vertex, Project, Track, OnCrv, OnSrf, OnPolysrf };

const char* snapName(SnapKind k);
// Snap kinds DNURBS computes so far; the others are shown greyed out.
bool snapImplemented(SnapKind k);

struct SnapSettings {
    bool enabled = true;                                                 // the status bar's Osnap
    std::set<SnapKind> on = {SnapKind::End, SnapKind::Mid, SnapKind::Int, SnapKind::Near};
    double tolerance = 12.0;                                             // pixels
    // docs/commands/osnap_more.md (copied from snapModes() by the window, see applySnapModes):
    bool suspended = false;        // DisableOsnap: no snap at all, the kinds ticked stay ticked
    bool project = false;          // ProjectOsnap (the row's Project box): a snap's point is moved onto `plane`
    ON_Plane plane = ON_Plane::World_xy;  // the construction plane of the view the cursor is in
    bool lockedObjects = true;     // SnapToLocked: locked objects (or on locked layers) snap too (on by default, the user 2026-12-07)
    bool meshObjects = true;       // SnapToMeshObject: mesh vertices snap
    bool subdObjects = true;       // SnapToSubDObject: SubD control points and control net edges snap
};

// The switches of docs/commands/osnap_more.md, kept on this Mac (the window saves them when they change).
struct SnapModes {
    bool suspended = false;   // DisableOsnap
    bool showBar = true;      // ShowOsnap: the row of snap kinds shown
    bool project = false;     // ProjectOsnap
    bool smartTrack = false;  // SmartTrack
    bool locked = true;       // SnapToLocked (on by default: the user, 2026-12-07)
    bool mesh = true;         // SnapToMeshObject
    bool subd = true;         // SnapToSubDObject
    bool operator==(const SnapModes&) const = default;
};
SnapModes& snapModes();
// Called after a command or the window changed snapModes() (the window saves them and updates the status bar).
std::function<void()>& onSnapModesChanged();
void applySnapModes(SnapSettings& s, const SnapModes& m = snapModes());
// "DisableOsnap=No ShowOsnap=Yes ..." and back, for keeping them (unknown words are passed over; false: none read).
std::string snapModesText(const SnapModes& m);
bool readSnapModes(const std::string& text, SnapModes& m);
// The seven commands (DisableOsnap ... SnapToSubDObject): each toggles its switch, or sets it with a typed "On" / "Off"
// ("Yes" / "No"); the line for the history ("SmartTrack 已打开"). False: not one of them.
bool runSnapToggle(const std::string& command, const std::string& args, std::string& message);
bool isSnapToggle(const std::string& command);

struct SnapResult {
    SnapKind kind = SnapKind::None;
    ON_3dPoint point = ON_3dPoint::UnsetPoint;  // world coordinates
    explicit operator bool() const { return kind != SnapKind::None; }
};

// `last` is the command's previous point, needed for Perp.
// `extra`: point chains that are not in the document yet but can be snapped to (a polyline being drawn);
// `extraCurves`: the same as curves. Polycurves are snapped to segment by segment.
SnapResult findSnap(const Document& doc, const Projector& project, const ON_2dPoint& cursor,
                    const SnapSettings& settings, const std::optional<ON_3dPoint>& last = std::nullopt,
                    const std::vector<std::vector<ON_3dPoint>>& extra = {},
                    const std::vector<const ON_Curve*>& extraCurves = {},
                    const std::vector<ObjectId>& skip = {});  // objects not to snap to (e.g. those being dragged)

}  // namespace dn

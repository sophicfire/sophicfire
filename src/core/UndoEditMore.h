// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card undo_edit_more (docs/commands/undo_edit_more.md): the model-side work of EditPtOn, Weight, HBar,
// SelFacesToBoundary, RemovePerFaceColors, SaveGeometryOnly, PasteChangeToCurrentLayer, SetRedrawOff / On and DragMode.
// The commands are in commands/UndoEditMoreCommands.cpp; the window's part in MainWindowUndoEdit.cpp.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// ---- Edit points (EditPtOn): the points on a curve that its control points pull at, one for each control point PointsOn
// shows, at the Greville parameters (the average of the knots each control point acts over). A line's or polyline's are
// its corners. Empty for anything but a curve.
std::vector<double> editPointParameters(const ON_Curve& c);
std::vector<ON_3dPoint> editPoints(const ON_Geometry& g);
// The curve that runs through these edit points (as many as editPoints gives) at the same parameters: its control points
// worked out again, the knots, degree and weights kept. Null when the count is wrong or the points cannot be met.
std::unique_ptr<ON_Geometry> withEditPoints(const ON_Geometry& g, const std::vector<ON_3dPoint>& points);
// What PointsOn shows of an object: its edit points under EditPtOn, else its control points.
std::vector<ON_3dPoint> shownPoints(const Document& doc, ObjectId id);
// An object with shown points `indices` moved by `xf`: edit points under EditPtOn (the curve passes through them where
// they go, the other edit points stay), else as dragging control points does (soft transform, symmetry and all).
std::unique_ptr<ON_Geometry> shownPointsTransformed(const Document& doc, ObjectId id, const std::vector<int>& indices,
                                                    const ON_Xform& xf);

// ---- Weight: control points `indices` (as PointsOn numbers them) given weight `w` (0.01 to 100), staying where they are;
// a curve or an untrimmed single surface becomes rational. Null with `why` when it cannot be done.
std::unique_ptr<ON_Geometry> withWeight(const ON_Geometry& g, const std::vector<int>& indices, double w, std::string* why = nullptr);
// The weight of control point `index` (1 when the geometry is not rational; unset for anything without weights).
std::optional<double> controlPointWeight(const ON_Geometry& g, int index);

// ---- HBar: the curve changed as little as can be (its control points moved least) so that at parameter `t` it passes
// through `to`, with the first derivative `tangent` there when given (the handle's direction and length). Null when the
// curve cannot be changed so (a line has no room).
std::unique_ptr<ON_NurbsCurve> handlebarEdit(const ON_Curve& c, double t, const ON_3dPoint& to, const ON_3dVector* tangent);

// ---- SelFacesToBoundary: from SubD face `face` (its id) on to every face reached across edges that are neither creased
// (or sharp) nor open; the ids, the start first.
std::vector<unsigned> subdFacesToBoundary(const ON_SubD& s, unsigned face);

// ---- RemovePerFaceColors: a copy of a polysurface or SubD without its faces' own colours, or of a mesh without its
// vertex colours; `removed`: how many faces (or vertices) had one. Null when there were none.
std::unique_ptr<ON_Geometry> withoutPerFaceColors(const ON_Geometry& g, int* removed = nullptr);

// ---- SaveGeometryOnly: the objects and the tables they need (layers, linetypes, blocks, annotation styles, hatch
// patterns, units) written to a 3dm; no views, named views or construction planes, layer states or other settings.
bool saveGeometryOnly(const Document& doc, const std::string& path, std::string* error = nullptr);

// ---- PasteChangeToCurrentLayer: clipboard objects (as Paste reads them) added on the current layer. The caller holds
// the undo step.
std::vector<ObjectId> pasteToCurrentLayer(Document& doc, const std::string& bytes);

// ---- SetRedrawOff / SetRedrawOn: the viewports stop redrawing until turned on again. Turned on by itself (the user,
// 2026-11-16: so it is never left off) when the command file it was turned off in ends, or, typed on its own, when the
// next command ends.
bool redrawOff();
// `inFile`: turned off by a line of a command file that is playing.
void setRedrawOff(bool off, bool inFile = false);
// Called whenever it turns on or off (the window stops or starts its viewports).
std::function<void()>& redrawChanged();
// The window calls this when a command ends (`name`), and when a command file stops (`name` empty, `filePlaying` false):
// turns redraw on again when it is time. True when it did.
bool redrawCommandEnded(const std::string& name, bool filePlaying);

// ---- DragMode: how a dragged control point (or edit point) follows the mouse. Remembered between sessions by the window.
enum class DragMode { CPlane, World, View, UVN, ControlPolygon };
DragMode dragMode();
void setDragMode(DragMode m);
const char* dragModeName(DragMode m);
std::optional<DragMode> dragModeNamed(const std::string& name);
std::function<void()>& dragModeChanged();
// What a dragged point keeps to: a plane through it (CPlane, World, View, UVN), or a line (ControlPolygon on a curve).
struct DragConstraint {
    bool alongLine = false;
    ON_Plane plane = ON_xy_plane;
    ON_Line line;
};
// For shown point `index` of `id` at `from`, dragged in a viewport looking along `viewPlane`'s normal. World, if the view
// looks along the world's XY plane, and UVN or ControlPolygon where they mean nothing, fall back on the view or CPlane.
DragConstraint dragConstraint(const Document& doc, ObjectId id, int index, const ON_3dPoint& from, DragMode mode,
                              const ON_Plane& cplane, const ON_Plane& viewPlane);
// How far the mouse rays from `start` to `now` move a point kept to `c` (zero where a ray runs along the plane).
ON_3dVector dragMove(const DragConstraint& c, const ON_Line& start, const ON_Line& now);

}  // namespace dn

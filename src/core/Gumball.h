// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The gumball: handles on the selection for moving, rotating and scaling it directly.
// See docs/commands/gumball.md. Everything here works from a projection and view rays, so it can be
// tested without a viewport.

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Picking.h"

namespace dn {

// Kinds of handle: moving (arrows, patches, the centre ball, extrude dots), rotating (arcs), scaling (end dots).
enum GumballHandle : unsigned { GumballMoveHandles = 1u, GumballRotateHandles = 2u, GumballScaleHandles = 4u, GumballAllHandles = 7u };
enum class GumballPart {
    None,
    MoveX, MoveY, MoveZ,        // arrows
    RotateX, RotateY, RotateZ,  // arcs round the axis
    ScaleX, ScaleY, ScaleZ,     // small hollow squares on dashed lines opposite the arrows
    PlaneYZ, PlaneZX, PlaneXY,  // patches between two axes (named by the plane; the axis index is its normal)
    Center,                     // ball: free move in the construction plane
    ExtrudeX, ExtrudeY, ExtrudeZ,  // dots on the arrows' shafts
};
// The axis a part works along or round (0 x, 1 y, 2 z); -1 for None and Center.
int gumballAxis(GumballPart p);
bool isMovePart(GumballPart p);
bool isRotatePart(GumballPart p);
bool isScalePart(GumballPart p);
bool isPlanePart(GumballPart p);
bool isExtrudePart(GumballPart p);

// Where the handles are, in world coordinates, for one view. `frame` is centred on the selection with
// the construction plane's axes; `size` is the world length of an arrow (the viewport picks it so the
// gumball looks the same size on screen at any zoom).
struct GumballShape {
    ON_Plane frame;
    double size = 1;
    std::array<bool, 3> axisShown{};   // arrow and scale box (hidden when the axis points at the viewer)
    std::array<bool, 3> planeShown{};  // arc round this axis and the patch normal to it (hidden edge-on)
    bool extrudable = true;            // extrude dots (not for control points only)
    // Which handles show and can be picked (GumballHandle bits; G / R / S in docs/commands/subd_keys_modes.md show one
    // kind alone).
    unsigned handles = 7;
    ON_3dVector axis(int a) const { return a == 0 ? frame.xaxis : (a == 1 ? frame.yaxis : frame.zaxis); }
    ON_3dPoint tip(int a) const { return frame.origin + size * axis(a); }
    // Scale handle: a small hollow square at the end of a dashed line on the far side of the arrow.
    ON_3dPoint scaleBox(int a) const { return frame.origin - 0.9 * size * axis(a); }
    ON_3dPoint extrudeDot(int a) const { return frame.origin + 0.55 * size * axis(a); }
    std::vector<ON_3dPoint> arc(int a) const;          // quarter arc between the other two axes
    std::array<ON_3dPoint, 4> patch(int a) const;      // small square between the other two axes
};
// `pixels`: the arrow's length on screen when it lies across the view.
GumballShape gumballShape(const ON_Plane& frame, double size, double pixels, const Projector& project);
// The handle under the cursor (centre, scale boxes, arrows, patches, arcs, in that order of priority).
GumballPart gumballPick(const GumballShape& g, const Projector& project, const ON_2dPoint& cursor);

// Which way the gumball's axes point: the selected object's own frame, the viewport's construction
// plane, or the world axes.
enum class GumballAlign { Object, CPlane, World };
// The kind of handle a part is (a GumballHandle bit; 0 for None).
unsigned gumballHandleOf(GumballPart p);
// The axes (origin unused) for `align`. Object: the frame shared by every object being acted on (the
// selected ones and those whose control points are selected); when they differ, the construction plane.
// One SubD face or edge picked on its own (docs/commands/subd_keys_modes.md) sets the axes unless World: a face's Z
// along its normal and X along its first edge; an edge's X along it and Z the mean of its faces' normals.
ON_Plane gumballAxes(const Document& doc, GumballAlign align, const ON_Plane& cplane);

// Where the gumball sits: the centre of the selected objects' bounding box and the selected control
// points. Unset when nothing is selected.
ON_3dPoint gumballCenter(const Document& doc);

// After a gumball drag the gumball stays where the drag took it, rather than jumping to the centre of the
// moved objects' bounding box (which shifts as a curve turns, so the next turn would be round another
// point). The pin holds while the same objects and points stay selected and nothing else moves them.
struct GumballPin {
    std::vector<ObjectId> selected;
    std::map<ObjectId, std::vector<int>> points;
    ON_3dPoint boxCenter = ON_3dPoint::UnsetPoint;  // gumballCenter() just after the drag
    ON_3dPoint at = ON_3dPoint::UnsetPoint;         // where the gumball stays
};
GumballPin pinGumball(const Document& doc, const ON_3dPoint& at);
// The pinned place while the pin holds, otherwise gumballCenter().
ON_3dPoint gumballCenter(const Document& doc, const std::optional<GumballPin>& pin);

// A drag on `part` from the view ray `from` to the view ray `to` (lines through the cursor into the
// scene). `snap`, when set, replaces the cursor for moves and scales (projected onto the axis or plane).
// `cplane` is the viewport's construction plane (the centre ball moves in it, through the gumball's
// centre); `ortho` keeps a centre or patch drag along one of the gumball's axes in that plane, and turns a
// rotation in quarter turns (90 degrees).
struct GumballDrag {
    bool ok = false;
    ON_Xform xf = ON_Xform::IdentityTransformation;
    double value = 0;  // distance (moves), degrees (rotations) or factor (scales)
    ON_3dVector move = ON_3dVector::ZeroVector;
};
// `rotateStep` (degrees, > 0): a rotation turns in steps of it (docs/commands/subd_keys_modes.md, rotation snap); Ortho
// still makes quarter turns.
GumballDrag gumballDrag(const GumballShape& g, GumballPart part, const ON_Line& from, const ON_Line& to,
                        const ON_Plane& cplane, const std::optional<ON_3dPoint>& snap = std::nullopt, bool ortho = false,
                        double rotateStep = 0);
// A typed value for an arrow (distance), arc (degrees) or scale box (factor).
std::optional<ON_Xform> gumballTyped(const ON_Plane& frame, GumballPart part, double value);
// The status-bar text for a drag's value.
std::string gumballReadout(const Document& doc, GumballPart part, double value);

// Gumball extrusion of the selected objects along `v`: curves as ExtrudeCrv makes them (open), surfaces
// into closed solids. The objects made, with the layer each goes on.
struct Extrusion {
    std::unique_ptr<ON_Brep> brep;
    int layer = 0;
    ON_Plane frame = ON_Plane::World_xy;  // the original's direction
};
std::vector<Extrusion> gumballExtrusions(const Document& doc, const ON_3dVector& v);
// Whether anything selected can be extruded (objects, not just control points).
bool canGumballExtrude(const Document& doc);
Preview gumballExtrudePreview(const Document& doc, const ON_3dVector& v);
// Adds the extrusions as one undo step and selects them (the originals stay). Returns how many.
size_t applyGumballExtrude(Document& doc, const ON_3dVector& v);

// What a gumball drag would do, as a preview: the moved targets highlighted, the originals quiet
// (kept as they are when copying).
// `liveOnly`: leave out what the viewports draw live during a drag (whole objects moved rigidly), keeping
// only control points being moved, whose curves change shape.
Preview gumballPreview(const Document& doc, const ON_Xform& xf, bool copy, bool liveOnly = false);
// The objects a drag moves rigidly (shown live by the viewports): copies of the selected objects, or the
// targets moved whole (not those whose control points alone are moving).
std::vector<ObjectId> gumballLiveObjects(const Document& doc, bool copy);
// Does it, as one undo step. Copying adds transformed copies of the selected objects and selects them.
// Returns how many objects changed or were added.
size_t applyGumball(Document& doc, const ON_Xform& xf, bool copy);

}  // namespace dn

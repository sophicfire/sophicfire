// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Lasso, SelBrush, SelBrushPoints, SelBox and SelConnected (docs/commands/select_lasso_brush.md).
//
// A lasso is a freehand loop dragged on screen; a brush a freehand stroke with a round tip `radius` pixels across (its
// half width), the same on screen at any zoom. Both judge what lies where as the view shows it, like a box selection:
// a lasso takes what is wholly inside its loop (a window), a brush what it passes over (crossing). In Shaded views
// (`distance` given) what a face nearer the viewer hides there is passed over.
//
// SelBox judges in 3D: a box given like Box (two corners of its base, a height) takes what lies wholly inside it, or with
// Crossing what reaches into it. SelConnected follows from one object to those joined to it: curves whose ends meet,
// surfaces sharing an edge (and with Both, curves whose end lies on a surface's edge), on and on until nothing new joins.

#include <functional>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Picking.h"

namespace dn {

enum class StrokeShape { Lasso, Brush };

struct StrokeRequest {
    StrokeShape shape = StrokeShape::Lasso;
    std::vector<ON_2dPoint> path;  // on screen (the projector's space)
    double radius = 20;            // the brush's: half its width, in the same space
    bool points = false;           // pick shown control points (PointsOn), not objects
    unsigned subdKinds = 0;        // pick SubD parts of these kinds (SubDPick bits), not objects or points
    unsigned objectKinds = SelectAnyKind;  // the kinds of object taken (the selection filter)
    // Shaded views: how far from the viewer a point is (larger is farther); hidden things are passed over.
    std::function<double(const ON_3dPoint&)> distance;
};

struct StrokePick {
    std::vector<ObjectId> objects;
    std::vector<PointRef> points;
    std::vector<SubDPart> parts;
    size_t size() const { return objects.size() + points.size() + parts.size(); }
};

// Whether a point lies inside the loop (even-odd; the last point joins the first) / within `radius` of the stroke.
bool insideLasso(const std::vector<ON_2dPoint>& loop, const ON_2dPoint& p);
bool nearStroke(const std::vector<ON_2dPoint>& stroke, double radius, const ON_2dPoint& p);

// What a lasso or brush takes: SubD parts when `subdKinds` are asked for, else control points when `points`, else
// objects.
StrokePick strokePick(const Document& doc, const Projector& project, const StrokeRequest& r);

// SelBox: the box of `frame` spanning x, y and z (in its own coordinates).
struct Box3 {
    ON_Plane frame = ON_Plane::World_xy;
    ON_Interval x, y, z;
    bool contains(const ON_3dPoint& p) const;
    bool touches(const ON_3dPoint& a, const ON_3dPoint& b) const;  // the segment reaches into the box
};
// The box from two corners of its base (on `frame`'s plane, its x and y along `frame`'s) and a height (signed, along
// its normal; 0 gives a flat box).
Box3 boxFromCorners(const ON_Plane& frame, const ON_3dPoint& a, const ON_3dPoint& b, double height);
std::vector<ObjectId> pickInBox(const Document& doc, const Box3& box, bool crossing);
std::vector<PointRef> controlPointsInBox(const Document& doc, const Box3& box);

// SelConnected.
enum class ConnectKind { Curves, Surfaces, Both };
// `start` first, then the objects joined to it, ring after ring. Hidden and locked objects are passed over.
std::vector<ObjectId> connectedObjects(const Document& doc, ObjectId start, ConnectKind kind, double tolerance);

}  // namespace dn

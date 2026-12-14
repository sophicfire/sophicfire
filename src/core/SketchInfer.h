// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sketch drawing's inference (docs/commands/sketch_draw_infer.md): where a point being drawn goes. Near a point of a
// Sketch object or of any other object it takes that point (endpoint green dot, midpoint cyan diamond, centre of a face or
// circle yellow cross in a ring); near an edge, the point on it (red square); from the last point along the world X, Y or Z
// axis (a red, green or blue dashed line) or parallel / perpendicular to an edge (that edge turns purple / magenta); on the
// face under the cursor (a small blue diamond). The arrow keys lock an axis, Shift keeps the inference shown.
//
// Distances are measured on screen: the window gives the mouse ray and the size of a pixel (CommandContext::cursorRay and
// pixelSize). Without them (typed input, tests) the cursor's own point is used with a pixel of a two-hundredth of the
// model's size.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Preview;
struct CommandContext;

enum class InferKind { None, Endpoint, Midpoint, Center, OnEdge, OnFace, AxisX, AxisY, AxisZ, Parallel, Perpendicular };

// "Endpoint", "Midpoint", "Center", "On Edge", "On Face", "On Red Axis", "On Green Axis", "On Blue Axis", "Parallel",
// "Perpendicular"; "" for None.
const char* inferName(InferKind k);
// The marker drawn for a point inference: shape (Preview::SketchCue::Mark) and colour.
int inferShape(InferKind k);
ON_Color inferColor(InferKind k);

struct InferResult {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    InferKind kind = InferKind::None;
    // The guide from the last point: along an axis (`axis` 0 X, 1 Y, 2 Z; 3 an InferDirection along an edge, 4 one square to
    // an edge), or parallel / perpendicular to `edge`.
    std::optional<ON_Line> line;
    int axis = -1;
    // The edge the point lies on (OnEdge), or runs parallel or perpendicular to.
    std::optional<ON_Line> edge;
    // The face's plane (OnFace).
    std::optional<ON_Plane> plane;
    // The object (and brep face, -1: none) the point lies on, when known.
    std::uint64_t object = 0;
    int face = -1;
    bool locked = false;  // kept by an arrow key or Shift
    // From a remembered point (drawn earlier in the command, or hovered over): the dotted extension along an axis
    // (`guideAxis`) from that point to the point inferred (the user, 2026-11-15: closing a rectangle drawn with lines).
    std::optional<ON_Line> guide;
    int guideAxis = -1;
    // A second extension, from another remembered point, crossing the first at the point (card DCUT-2).
    std::optional<ON_Line> guide2;
    int guideAxis2 = -1;
    explicit operator bool() const { return point.IsValid(); }
};

// An extra direction to infer along, as the world axes are: from the last point and from every remembered point (card
// DCUT-2, docs/commands/draw_cut.md: DrawCut draws on a face whose edges need not run along the world's axes). Parallel to an
// edge or a segment drawn (purple), or square to one (magenta).
struct InferDirection {
    ON_3dVector dir = ON_3dVector::ZeroVector;
    bool perpendicular = false;
    std::optional<ON_Line> edge;  // the edge or segment it follows, drawn with the guide
};

struct InferQuery {
    ON_3dPoint cursor = ON_3dPoint::UnsetPoint;  // the cursor's point: on the face under it, else on the ground
    std::optional<ON_Line> ray;                  // the mouse ray, from the viewer
    std::function<double(const ON_3dPoint&)> pixelSize;
    std::optional<std::pair<std::uint64_t, int>> face;  // the brep face under the cursor
    std::optional<ON_3dPoint> from;                     // the last point (axes, parallel, perpendicular)
    std::vector<ON_3dPoint> own;                        // the command's own points so far (endpoints too)
    // Points the extensions run from: the command's own points and the points hovered over lately.
    std::vector<ON_3dPoint> tracked;
    int lockAxis = -1;                                  // 0 X, 1 Y, 2 Z (arrow keys)
    std::optional<InferResult> lock;                    // Shift: the inference kept
    // Drawing in a plane (a rectangle's, circle's ... after its first point): the result is kept in it, and only the
    // axes lying in it are offered.
    std::optional<ON_Plane> plane;
    // More directions than the world axes (in the plane, when there is one). Empty for Sketch drawing.
    std::vector<InferDirection> directions;
    // Where two extensions from different remembered points cross is a point too (DrawCut; not Sketch drawing).
    bool guideCrossings = false;
};

// What a drawing command adds to the inference (DrawCut): points the extensions always run from (a face's corners and
// edge middles, other cutters' corners) and the directions above.
struct InferExtras {
    std::vector<ON_3dPoint> tracked;
    std::vector<InferDirection> directions;
};

InferResult sketchInfer(const Document& doc, const InferQuery& q);

// The plane (origin `at`) for drawing on a face with this normal: flat faces the world X and Y, standing ones "up x normal"
// and "normal x that".
ON_Plane sketchDrawingPlane(const ON_3dPoint& at, const ON_3dVector& normal);
// The plane of a brep face (any object's), turned as the face is; false when it is not flat.
bool sketchFacePlane(const Document& doc, std::uint64_t id, int face, ON_Plane& out);
// Which world plane a plane with normal n lies in: 0 none, 1 XY, 2 XZ, 3 YZ (within a degree).
int sketchAxisPlane(const ON_3dVector& n);
ON_Color sketchAxisPlaneColor(int axisPlane);

// The Sketch object drawing these points goes into: the one the first point touches (lies on a point, edge or face of),
// else a later one, else one an edge of the chain crosses; 0 for a new object.
std::uint64_t sketchTargetFor(const Document& doc, const std::vector<ON_3dPoint>& pts, bool closed);
// Typed sides ("8s"): the number, or nothing.
std::optional<int> parseSides(const std::string& text);

// The point of a line nearest a ray (the ray as an infinite line); the line's own point when they are parallel.
ON_3dPoint closestOnLineToRay(const ON_Line& line, const ON_Line& ray);
// A point on a plane under the cursor: the ray through the plane, else the cursor's point moved onto it.
ON_3dPoint ontoPlane(const ON_Plane& plane, const ON_3dPoint& cursor, const std::optional<ON_Line>& ray);

// The cue for a result in a preview: its marker, the axis or edge line, the axis plane of the face under the cursor (or the
// ground's) with that face tinted, and the dimension beside the cursor.
void addSketchCue(Preview& pv, const Document& doc, const CommandContext& ctx, const InferResult& r,
                  const std::optional<ON_3dPoint>& from, const std::string& dimension);

// A drawing command's inference state (the arrow-key axis lock and Shift's lock), kept between previews.
class SketchInferState {
public:
    // Typed "LockX", "LockY", "LockZ" (the same again unlocks) or "LockOff"; true when the text was one of them.
    bool typed(const std::string& text);
    int axis() const { return m_axis; }
    void reset()
    {
        m_axis = -1;
        m_lock.reset();
    }
    // Infers for the cursor in the context (its ray, pixel size, face under the cursor, Shift), keeping Shift's lock.
    // `face`: the brep face under the cursor (a clicked face's; unset: the context's for the preview).
    InferResult infer(const Document& doc, const CommandContext& ctx, const ON_3dPoint& cursor,
                      const std::optional<ON_3dPoint>& from, const std::vector<ON_3dPoint>& own,
                      const std::optional<ON_Plane>& plane = std::nullopt,
                      std::optional<std::optional<std::pair<std::uint64_t, int>>> face = std::nullopt,
                      const InferExtras* extras = nullptr) const;
    // The last result, for typed lengths (the direction it points in).
    const InferResult& last() const { return m_last; }
    // The points hovered over lately (endpoints, midpoints, centres), which extensions run from.
    const std::vector<ON_3dPoint>& tracked() const { return m_tracked; }

private:
    mutable std::vector<ON_3dPoint> m_tracked;
    int m_axis = -1;
    mutable std::optional<InferResult> m_lock;
    mutable InferResult m_last;
};

// ---- SmartTrack (docs/commands/osnap_more.md, card osnap_more): the same remembered points and extensions as Sketch
// drawing's, for every command that asks for a point. Resting on a snap point a moment remembers it (a small white dot);
// from then on the cursor is drawn to the construction plane's horizontal and vertical through it, to a line's extension
// past its end, and to where two such guides cross.
struct TrackPoint {
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
    // The directions of the lines and curves that end or turn there, each extended past it (a polyline's corner: both of its
    // segments; the user, 2026-11-16: polylines gave no extension).
    std::vector<ON_3dVector> along;
};

struct TrackQuery {
    ON_3dPoint cursor = ON_3dPoint::UnsetPoint;  // the cursor's point on the construction plane
    std::optional<ON_Line> ray;                  // the mouse ray
    std::function<double(const ON_3dPoint&)> pixelSize;  // unset: a hundredth of a unit
    ON_Plane plane = ON_Plane::World_xy;         // horizontal and vertical are its x and y
    double tolerance = 10;                       // pixels
};

struct TrackResult {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    // The guides it lies on, each from its remembered point to the result; `axes`: 0 the plane's x, 1 its y, 2 an extension.
    std::vector<ON_Line> guides;
    std::vector<int> axes;
    explicit operator bool() const { return point.IsValid(); }
};

TrackResult smartTrack(const std::vector<TrackPoint>& tracked, const TrackQuery& q);
// The directions, pointing out past p, of every shown curve or edge that ends at p or turns there (a polyline's or a
// polycurve's corner, open or closed, a curve's end, a surface's or polysurface's edge ending there): its extensions.
std::vector<ON_3dVector> curveDirectionsAt(const Document& doc, const ON_3dPoint& p);
// The guides and remembered points drawn in a preview (its Sketch cue: dashed lines and small white dots).
void addTrackCue(Preview& pv, const std::vector<TrackPoint>& tracked, const TrackResult& r);

// The points remembered while the cursor moves: a snap point rested on for kDwellMs is added (at most kMaxPoints, the
// oldest dropped); resting again on one remembered forgets it.
class SmartTracker {
public:
    static constexpr double kDwellMs = 450;
    static constexpr size_t kMaxPoints = 4;
    // The snap point under the cursor (none: not on one) at time `ms`; true when the remembered points changed.
    bool hover(const std::optional<TrackPoint>& p, double ms, double tol = 1e-9);
    const std::vector<TrackPoint>& points() const { return m_points; }
    void clear()
    {
        m_points.clear();
        m_at.reset();
    }

private:
    std::vector<TrackPoint> m_points;
    std::optional<TrackPoint> m_at;  // the point rested on now
    double m_since = 0;
    bool m_done = false;             // already remembered (or forgotten) during this rest
};

}  // namespace dn

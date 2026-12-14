// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44D (docs/commands/nodes_handles.md): handles in the 3D viewports for a node's inputs. An arrow drags a length,
// a ring a radius, an arc an angle, a dot a point (or a plane's origin, or a vector's tip). Which inputs get which
// handle is declared per node kind (handleDecls); any point or plane input gets a dot; any number input can be given
// an arrow along an axis by the node's "handles.arrows" setting. Dragging a handle writes the value it stands for into
// the graph: the node's own value, or the Number / Slider / Integer / Point / Vector / Plane node feeding that input
// (through reroute points). No Qt here: everything works from view rays, so it is tested without a viewport.

#include <optional>
#include <string>
#include <vector>

#include "core/Picking.h"
#include "core/nodes/NodeGraph.h"

namespace dn::nodes::handles {

enum class Shape {
    Arrow,   // a length along a direction from a base: tip = base + value * scale * direction
    Ring,    // a radius round a centre in a plane
    Angle,   // degrees round the plane's normal through its origin, from its X axis
    Point,   // a position
    Vector,  // a vector drawn from a base: the dot is at base + vector
    Plane,   // a plane's origin (the dot), its axes kept
};
const char* shapeName(Shape s);  // "arrow", "ring", "angle", "point", "vector", "plane"

// What a handle shows: a number (Arrow, Ring, Angle) or a point / vector / plane origin.
struct HandleValue {
    double number = 0;
    ON_3dPoint point = ON_3dPoint::Origin;  // Point, Plane: the position; Vector: the vector as a point
};

// Where a drag writes. `inputs` is one input (a number, a point, a vector, a plane) or three (X, Y, Z of a Point or
// Vector node).
struct Target {
    // How the value is written: a number; a point, vector or plane (the plane's axes kept, its origin moved) as one
    // value; or the three numbers X, Y, Z of a Point or Vector node.
    enum class Write { Number, Point, Vector, Plane, XYZ };
    Write write = Write::Number;
    NodeId node = 0;
    std::vector<std::string> inputs;
    bool integer = false;              // whole numbers (an Integer node or input, a Number set to integer)
    std::optional<double> min, max;    // a slider's range
    int decimals = -1;                 // a slider's or number's rounding (-1: none)
    ON_Plane plane = ON_Plane::World_xy;  // Plane targets: the axes kept while the origin moves
};

struct Handle {
    NodeId node = 0;   // the node whose input it shows
    std::string id;    // unique for the node: the input's name ("Radius"), "Center", "arrow:Height"
    std::string input;
    Shape shape = Shape::Arrow;
    // The frame: Arrow: base = frame.origin, direction = frame.zaxis (unit). Ring, Angle: the plane (Angle starts at its
    // X axis). Point, Vector, Plane: frame.origin is the base (a vector's start).
    ON_Plane frame = ON_Plane::World_xy;
    double scale = 1;  // Arrow: world length of one unit of value (a scale factor's arrow is as long as the geometry)
    double size = 1;   // Angle: the arc's radius (from the geometry)
    HandleValue value;
    bool editable = false;
    std::string why;   // when not editable: what drives it ("linked from Fit Curve")
    Target target;
    // Where the handle is grabbed (the dot): the arrow's tip, the ring's point on its X axis, the angle's end, the point.
    ON_3dPoint grip() const;
};

// One declared handle of a kind: which input, which shape, and where it sits (named inputs of the same node).
struct Decl {
    std::string input;  // the input dragged
    Shape shape = Shape::Arrow;
    std::string frame;  // a Plane input the handle sits in (Ring, Angle, Arrow along its Z), or a Point input (its origin)
    std::string axis;   // Arrow: a Vector input giving the direction, or "x" / "y" / "z" (of the frame, else world)
    std::string at;     // a Geometry input whose bounding box centre is the base (Arrow, Vector, Angle), else the frame
    bool scaleByGeometry = false;  // Arrow: one unit of value is the geometry's size (scale factors)
    // Card 45C: Arrow: one unit of value is as long as the first number of this output of the node (a storey's height
    // for a storey count, a metre in model units for lengths given in metres); the base at the geometry's foot.
    std::string scaleOutput;
    bool fromBottom = false;
};
// The declared handles of a kind (empty for kinds without any). Point and Plane inputs not declared get a dot each.
const std::vector<Decl>& handleDecls(const std::string& kind);
// Every kind with declared handles.
std::vector<std::string> kindsWithHandles();

// The node's setting naming extra arrows for number inputs: "handles.arrows" = "Height:z; Width:x" (an axis x, y, z,
// -x, -y, -z, or "x,y,z"); and "handles.pin" = "1": its handles show whether it is selected or not.
constexpr const char* kArrowsProp = "handles.arrows";
constexpr const char* kPinProp = "handles.pin";
struct ExtraArrow {
    std::string input;
    ON_3dVector axis = ON_3dVector::ZAxis;
};
std::vector<ExtraArrow> readExtraArrows(const std::string& text);
std::string writeExtraArrows(const std::vector<ExtraArrow>& arrows);
// The axis words read: "x", "-y", "0,0.5,1" ...; nothing when it is not one.
std::optional<ON_3dVector> readAxis(const std::string& text);

// The handles of one node, from what its inputs hold now (own values, or the computed outputs of the nodes linked in).
std::vector<Handle> handlesOf(const Graph& g, NodeId id);
// What the viewports show: the handles of the selected nodes, of pinned nodes, and of the nodes a selected Number,
// Slider, Integer, Point, Vector or Plane node drives (its handles on the nodes downstream it feeds directly or through
// reroute points). Each handle once.
std::vector<Handle> shownHandles(const Graph& g, const std::vector<NodeId>& selected);

// ---- dragging
struct DragOptions {
    std::optional<ON_3dPoint> snap;  // an object snap: replaces the cursor (projected onto the arrow, ring or plane)
    double gridStep = 0;             // > 0: lengths, radii and positions (in the construction plane) in steps of it
    double angleStep = 0;            // > 0: angles in steps of it (degrees)
    ON_Plane cplane = ON_Plane::World_xy;  // points move in a plane parallel to it through the point
    bool vertical = false;           // points move along the construction plane's normal instead
};
// A drag in progress: the value follows the view ray from where the drag began. Angles keep counting past a half turn.
class Drag {
public:
    Drag(Handle h, const ON_Line& startRay);
    // The value for the cursor's ray now; nothing when the ray says nothing (parallel to the arrow's line or the plane).
    std::optional<HandleValue> update(const ON_Line& ray, const DragOptions& o = {});
    const Handle& handle() const { return m_h; }
    const HandleValue& value() const { return m_value; }  // the latest
    bool moved() const { return m_moved; }

private:
    Handle m_h;
    ON_Line m_start;
    HandleValue m_value;
    bool m_moved = false;
    double m_lastAngle = 0, m_turned = 0;  // Angle: the raw angle at the last update, and the angle swept from the start
    std::optional<double> m_startMeasure;  // Arrow, Ring, Angle: what the start ray measured
    std::optional<ON_3dPoint> m_startHit;  // Point, Vector, Plane: where the start ray met the moving plane
};

// The value made fit for the target: whole for integers, rounded to the decimals, kept in a slider's range.
HandleValue fitted(const Handle& h, HandleValue v);
// Writes the value into the graph (the target's inputs). False when the handle cannot be changed.
bool apply(Graph& g, const Handle& h, const HandleValue& v);
// A typed value read for the handle: a number, or "x,y,z" for a point, vector or plane origin. Nothing when it does
// not read.
std::optional<HandleValue> readTyped(const Handle& h, const std::string& text);
// The value as the handle's label shows it ("Radius 12.5", "Angle 30°", "Center 1,2,0").
std::string label(const Handle& h, const HandleValue& v);
std::string valueText(const Handle& h, const HandleValue& v);

// ---- picking on screen
// Points along the handle's drawing in world space (the arrow's shaft, the ring, the arc), for drawing and picking.
std::vector<ON_3dPoint> outline(const Handle& h, const HandleValue& v, int segments = 64);
// The handle under the cursor (within `pixels`; dots before lines), as an index into `hs`; -1 when none.
int pick(const std::vector<Handle>& hs, const Projector& project, const ON_2dPoint& cursor, double pixels = 8);

}  // namespace dn::nodes::handles

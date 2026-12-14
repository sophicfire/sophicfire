// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card DCUT (docs/commands/draw_cut.md): a cutter drawn on a face. A flat shape (rectangle, circle, polygon, polyline, any
// closed curve) is drawn in a plane on a face of a solid, given a depth, and used: taken away (Cut), added (Join), kept
// where it meets (Intersect), cut off as a piece of its own (Slice), pressed in as a sunk plate with a gap round it
// (Inset), only scored into the faces (Knife), or only made (Make). The ideas come from public descriptions of
// hard-surface cutter tools; the names, options and code are our own.
//
// The cutter stays live: it is an object of its own on the Cutters layer (a closed solid, drawn as wires) that keeps how it
// was made (its recipe, CutSpec, as the object's user text DNURBS.Cutter, so it is in the 3dm file), and the target gets a
// Boolean layer in its modifier stack (core/Modifiers.h, card 62A) that holds a copy of the cutter and the cutter's ID.
// When the cutter object changes (moved, turned, made again by EditCutters), every Boolean layer using it takes the new
// cutter and the target is worked out again from that layer (Document::replace calls cutterAfterReplace). ApplyCutters
// bakes the Boolean layers into the base.
//
// Everything here reuses what exists: booleanSets / MeshBoolean for the cut, extrudeCurve / extrudeCurveTapered for the
// cutter, offsetCurve for frames and gaps, cutBrep for Knife, finishEdges for the rims.
//
// No Qt. Answers in English (for the AI client).

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/ObjectInfo.h"

namespace dn {

class Document;
struct Object;
struct Modifier;
using ObjectId = std::uint64_t;

// Card MTOOLS: Gap, a line drawn across the object splits it into panels with a gap between them.
enum class CutMode { Cut, Join, Slice, Intersect, Inset, Knife, Make, Loop, Gap };
// Card MTOOLS: Plane, a cutting plane through a line drawn on the face, tilted about that line by Tilt.
enum class CutShape { Rect, Circle, Polygon, Polyline, Custom, Curve, Ring, Plane };
enum class CutAlign { Surface, View, CPlane, Object };
enum class CutDepth { Value, Through, ToFace };
enum class CutSide { None, Top, Bottom, Both };
// Card DCUT-4: how the outline's corners are finished. Auto: by Fillet= / Chamfer= (as before card DCUT-4).
enum class CutCorner { Auto, Sharp, Round, Chamfer };
// Card DCUT-4: the cross-section of a Loop groove.
enum class LoopProfile { Square, Round, V };

const char* cutModeName(CutMode m);
const char* cutShapeName(CutShape s);
const char* cutAlignName(CutAlign a);
const char* cutSideName(CutSide s);
std::optional<CutMode> cutModeNamed(const std::string& s);
std::optional<CutShape> cutShapeNamed(const std::string& s);
std::optional<CutAlign> cutAlignNamed(const std::string& s);
std::optional<CutSide> cutSideNamed(const std::string& s);
const char* cutCornerName(CutCorner c);
std::optional<CutCorner> cutCornerNamed(const std::string& s);
const char* loopProfileName(LoopProfile p);
std::optional<LoopProfile> loopProfileNamed(const std::string& s);

// How a cutter is made. Points and sizes are in the drawing plane's coordinates (x along plane.xaxis, y along plane.yaxis,
// from plane.origin); the plane's z points out of the face (away from the solid).
// DrawCut follow-up 2: the frame Mirror and Radial use (MirrorFrame=).
enum class CutFrame { Object, World, CPlane };
const char* cutFrameName(CutFrame f);
std::optional<CutFrame> cutFrameNamed(const std::string& s);

struct CutSpec {
    CutMode mode = CutMode::Cut;
    CutShape shape = CutShape::Rect;
    CutAlign align = CutAlign::Surface;
    ON_Plane plane = ON_Plane::World_xy;
    // Rect: width (along x) and height (along y), turned by `angle` degrees; from its centre (plane origin) or, with
    // fromCenter false, from its corner at the plane origin.
    double width = 10, height = 10, angle = 0;
    bool fromCenter = true;
    double radius = 5;  // Circle, Polygon (the corners' circle)
    int sides = 6;      // Polygon
    // Polyline: its points (x, y); closed, or open (then it needs a thickness: a panel line).
    std::vector<ON_2dPoint> points;
    bool closed = true;
    // Custom: any closed planar curve (world), laid flat into the plane along its normal.
    std::shared_ptr<const ON_Curve> custom;
    // The custom curve given in the plane's own x,y (world XY standing for the plane): a cutter's outline taken to
    // another face. Otherwise it is in world coordinates, projected onto the plane.
    bool customLocal = false;
    // Depth: a value, through the whole target, or to the face on the other side.
    CutDepth depthKind = CutDepth::Through;
    double depth = 5;
    double offset = 0;  // the cutter's far end lifted this much more out of the face (the clearance found is added)
    double fillet = 0, chamfer = 0;  // the outline's corners rounded / cut
    CutSide side = CutSide::None;    // the cut's rims rounded by edgeFillet (or by fillet when edgeFillet is 0)
    double edgeFillet = 0;
    double taper = 0;      // the walls drafted in by this many degrees going in
    double wedge = -1;     // 0..1: the floor slopes up to the face from this share of the length along x; below 0: none
    double thickness = 0;  // an open polyline's width; a closed outline made a frame this wide; Inset: how far it is pressed in
    double gap = -1;       // Inset: the slot round the plate (below 0: half the thickness)
    int arrayCount = 1;    // copies in a row (the first counts)
    double arraySpacing = 0;
    int arrayAxis = 0;     // 0 the plane's x, 1 its y
    int radialCount = 0;   // copies round the radial centre, about the plane's normal (0, 1: none)
    ON_3dPoint radialCenter = ON_3dPoint::UnsetPoint;
    // ---- card DCUT-4 ----
    // The outline's corners (Rect, Polygon, Polyline open or closed, Custom with corners): rounded or cut by cornerSize
    // (0: a share of the shape, 15% of its shorter side); Auto leaves them to Fillet= and Chamfer=.
    CutCorner corner = CutCorner::Auto;
    double cornerSize = 0;
    // A grid: arrayRows rows of the row, arrayRowSpacing apart along the other axis of the plane. A spacing of 0 is
    // worked out: one and a half times the outline's extent that way.
    int arrayRows = 1;
    double arrayRowSpacing = 0;
    // The radial copies spread over radialAngle degrees (360: all round, evenly; less: an arc, both ends taken), each
    // turned to face the centre (radialTurn) or kept as drawn and only moved; about radialAxis (unset: the plane's normal).
    double radialAngle = 360;
    bool radialTurn = true;
    ON_3dVector radialAxis = ON_3dVector::ZeroVector;
    // Shape=Curve: a free curve from `points` (and `closed`): through them (curveThrough) or with them as its control
    // points; open, it needs a thickness (a curved slot).
    bool curveThrough = true;
    // Shape=Ring: a ring of `radius` and this width (0: ringInner, else Thickness, else a quarter of the radius).
    double ringWidth = 0, ringInner = 0;
    // Mode=Loop: a groove all the way round the object where a plane cuts it. Across: the plane through the point drawn
    // at, square to the face and along the shape's own y (Rotate90 turns it); else (LoopPlane=Face) the face's own plane
    // moved loopOffset into the object (a seam the same distance from the face all round). loopWidth 0: worked out from
    // the object's size; the depth is Depth= (a value; else half the width).
    double loopWidth = 0;
    LoopProfile profile = LoopProfile::Square;
    bool loopAcross = true;
    double loopOffset = 0;
    // ---- card MTOOLS ----
    // Shape=Plane: the line from points[0] to points[1] (in the plane's x,y) on the face; the cutting plane holds that line
    // and leans from straight into the face by `tilt` degrees (towards the line's left); the side on the line's left is
    // taken away (`flip`: the right). It always goes through the whole object.
    double tilt = 0;
    bool flip = false;
    // MTOOLS follow-up (the plane's gizmo): after the lean, `roll` turns the plane about its own in-plane axis across the
    // line (so it can lean any way), `spin` turns it about its normal (the cut is the same; the frame and the drawn square
    // turn) and `slide` moves it within itself (x along the line, y across); Offset= (`offset` above, which a plane has
    // no other use for) moves it along its normal, towards the side taken away. Degrees and lengths.
    double roll = 0, spin = 0;
    ON_2dVector slide = ON_2dVector::ZeroVector;
    // Mode=Gap: the pieces' cut lips on a SubD creased (sharp) or kept soft with a narrow loop beside them.
    bool lipSharp = true;
    std::vector<ON_Plane> mirrors;  // each mirror plane (world): the cutters so far mirrored across it, kept too
    // DrawCut follow-up 2 (docs/commands/model_tools.md, "Mirror frame"): what Mirror's X, Y, Z and Radial's middle are
    // taken in: the object's own frame (its middle and axes, turned with it), the world's axes through the object's box
    // middle, or the construction plane's axes through the object's middle. `frame` is that frame as resolved when the
    // cutter was made (turned with the object); unset in older recipes (then the box middle, as before).
    CutFrame modFrame = CutFrame::Object;
    ON_Plane frame;
    bool frameSet = false;
    double angleSnap = 45;          // drawing a polyline (people): the angle steps (0: off)
    bool live = true;
    std::string targetUuid;  // the target's ID as text (for listing and for the depth found again)
};

// "Mode=Cut;Shape=Rect;Plane=...;..." and back (the object's user text DNURBS.Cutter). False with `why` for a bad text.
std::string cutSpecText(const CutSpec& s);
bool cutSpecFromText(const std::string& text, CutSpec& s, std::string& why);
// The recipe moved with its cutter (a move, turn, mirror, scale of the cutter object).
void transformCutSpec(CutSpec& s, const ON_Xform& xf);

// The drawing plane on a face of a solid at a point on (or near) it: origin at the point on the face, z its outward normal
// there, x level (along world x on a face that looks up or down, else across the face, square to the world's up), y = z x
// x. False when the face is not there.
bool cutPlaneOnFace(const ON_Brep& b, int face, const ON_3dPoint& near, ON_Plane& out);

// The outline(s) in the drawing plane (world): the shape, its corners rounded or cut, an open polyline made a band of its
// thickness, a closed outline made a frame (`frameInner`: its inner outline, for a frame cut out as a ring). Null with
// `why` when it cannot be made.
std::unique_ptr<ON_Curve> cutOutline(const CutSpec& s, double tol, std::string& why);
// Card DCUT-4: the outline's corners as finished (round, chamfer, the size; size 0: none), from Corner= or Fillet= /
// Chamfer=.
struct CornerFinish {
    double round = 0, chamfer = 0;
};
CornerFinish cornerFinishOf(const CutSpec& s, double shorterSide);
// Card DCUT-4: Shape=Ring's width and Mode=Loop's width and depth as used (worked out when 0).
double ringWidthOf(const CutSpec& s);
double loopWidthOf(const CutSpec& s, const ON_BoundingBox& target);
double loopDepthOf(const CutSpec& s, const ON_BoundingBox& target);
// Card DCUT-4: Mode=Loop's plane (its normal along the loop's axis).
ON_Plane loopPlaneOf(const CutSpec& s);
// Card MTOOLS: Shape=Plane's cutting plane (world; its normal points to the side taken away). False when the line is too
// short.
bool cutPlaneOf(const CutSpec& s, ON_Plane& out);
// MTOOLS follow-up: the frame Tilt, Roll and Spin are measured from (the line along x, straight into the face along y) at
// the line's middle; false when the line is too short.
bool cutPlaneBase(const CutSpec& s, ON_Plane& out);
// MTOOLS follow-up: Tilt, Roll and Spin (degrees, into `s`) that turn the base frame to have x along `x` and y along `y`
// (an unflipped frame: y is where the plane goes into the object, its normal x cross y). False when they are not square.
bool setPlaneAngles(CutSpec& s, const ON_3dVector& x, const ON_3dVector& y);
// MTOOLS follow-up: the cutting plane's square drawn inside the target's bounding box `box` (grown by `margin`): the plane
// cut by the box, as a closed polygon (empty when the plane misses it).
std::vector<ON_3dPoint> planeInBox(const ON_Plane& p, const ON_BoundingBox& box, double margin);
// Card MTOOLS: Mode=Gap's width as used: Gap= (above 0), else Thickness=, else 0.5.
double gapWidthOf(const CutSpec& s);
// Card DCUT-4: the copies' places (array row and grid, radial, mirrors) as transforms, the first the drawn one.
std::vector<ON_Xform> cutCopyTransforms(const CutSpec& s, const ON_Brep* target, double tol);
// DrawCut follow-up 2: how many copies Array, Rows, Radial and Mirror make (the drawn one counts); a cutter of more than
// kMaxCutCopies is refused with what to do.
long cutCopyCount(const CutSpec& s);
// DrawCut follow-up 2: an object's own frame: its axes (the frame it carries when it was turned, else the axes its shape
// lies along when that fits it tighter than the world's, else the world's) and its middle (of its box in those axes).
ON_Plane objectFrameOf(const ON_Geometry& g, const ON_Plane& stored);
// The frame Mirror and Radial use for `kind`: the object's own, the world's axes through its box middle, or the
// construction plane's axes through its middle.
ON_Plane cutFrameFor(const Object& target, CutFrame kind, const ON_Plane& cplane);
constexpr long kMaxCutCopies = 128;

// A cutter made from its recipe against the target body (null `target`: the depth is a value). `solid`: every copy (the
// array, the radial copies, the mirrored ones) as one brep of separate closed shells; `inner`: Inset's plate cutter (the
// outline drawn in by the gap, from the face to `thickness` short of the floor). `top`, `bottom`: how far the cutter
// reaches out of and into the face from the plane.
struct CutterBuild {
    std::unique_ptr<ON_Brep> solid;
    std::unique_ptr<ON_Brep> inner;
    double top = 0, bottom = 0;
    int copies = 0;
    std::string why;
};
CutterBuild buildCutter(const CutSpec& s, const ON_Brep* target, double tol);

// Card DCUT's Boolean modifier layer (core/Modifiers.h ModKind::Boolean) applied: `input` (a closed polysurface or a
// closed mesh) with the cutter `shape` (every closed shell of it) by `op` ("Difference", "Union", "Intersection"), then
// moved by `move`, its rims rounded by `rim` on `side`. Null with `why` when it cannot be made.
// Card DCUT-3: `chamfer` cuts the rims flat (a chamfer of `rim`) instead of rounding them.
// Card MTOOLS: `keepNear` (a Gap's panel): of the pieces the cut leaves, only the one nearest this point is kept.
std::unique_ptr<ON_Geometry> applyCutterBoolean(const ON_Geometry& input, const ON_Geometry& shape, const std::string& op,
                                                const ON_3dVector& move, double rim, CutSide side, const ON_3dVector& up, double tol,
                                                std::string& why, bool chamfer = false, const ON_3dPoint* keepNear = nullptr);
// DrawCut follow-up 2: the Booleans that took a while are kept (the last dozen, by what went in), so a cutter that did not
// change, or one worked out in the background first (drawCutWarmup), is not cut again. Tests: how often one was reused,
// and forget them.
int cutMemoHits();
void clearCutMemo();

// Card DCUT-3: how a recipe finishes the cut's rims. Side= picks the rims; EdgeFillet= (else Fillet=) rounds them, Chamfer=
// with a Side (and no EdgeFillet) cuts them flat instead. size 0: the rims are left sharp.
struct RimFinish {
    double size = 0;
    CutSide side = CutSide::None;
    bool chamfer = false;
};
RimFinish rimOf(const CutSpec& s);

// Card DCUT-3: a quick look at a cut while the shape or a handle is dragged: the cutter and the target's coarse mesh put
// through the mesh Boolean, and the result's sharp edges near the cutter (the cut's rim, walls and floor) as polylines.
// The target's coarse mesh is kept between calls (for the same geometry). `ms` how long it took.
struct CoarseCut {
    std::vector<ON_Polyline> edges;
    bool ok = false;
    double ms = 0;
    int triangles = 0;  // of the target's coarse mesh
    std::string why;
};
CoarseCut coarseCutPreview(const std::shared_ptr<const ON_Geometry>& target, const ON_Brep& cutter, CutMode mode, double tol);

// ---- on the document ----------------------------------------------------------------------------------------------------

// The layer the cutters go on (made, wires-only colour, when missing).
int cuttersLayer(Document& doc);
// The recipe kept on a cutter object (none: not a cutter made by DrawCut).
std::optional<CutSpec> cutSpecOf(const Object& o);
// The objects whose stacks have a Boolean layer using this cutter object (by its ID), each with those layers' indices.
std::vector<std::pair<ObjectId, std::vector<int>>> cutterUsers(const Document& doc, ObjectId cutter);
// The cutter objects a target's Boolean layers use (that are still there), in layer order.
std::vector<ObjectId> cuttersOf(const Document& doc, ObjectId target);
// Called by Document::replace for every object: when it is a cutter (a DrawCut recipe on it, or used by a Boolean layer),
// its recipe follows `xf` and every Boolean layer using it takes its new shape; the targets are worked out again.
void cutterAfterReplace(Document& doc, ObjectId id, const ON_Xform* xf);

// What DrawCut did, for its answer.
struct DrawCutResult {
    bool ok = false;
    std::string why;
    ObjectId target = 0, cutter = 0, piece = 0;  // piece: Slice's or Inset's new object
    std::string layer;                           // the Boolean layer's id on the target ("m3")
    int cutNumber = 0;                           // cut<N>.floor ...
    double volumeBefore = 0, volumeAfter = 0, pieceVolume = 0;
    int facesBefore = 0, facesAfter = 0;
    std::vector<std::string> newFaces;  // names of the faces the cut made (cut3.floor, cut3.wall.n ...)
    std::vector<ObjectId> panels;       // card MTOOLS: the other pieces (Mode=Gap's panels, a SubD's pieces), the target the first
    int copies = 0;
    std::string note;
    std::string text() const;  // one paragraph for the command line and the AI client
    // DrawCut follow-up 2: how long each step took (milliseconds), in order.
    std::vector<std::pair<std::string, double>> steps;
};

// The cut made on the document as one change of the open undo step: `target` (0 for Make) cut by a cutter made from `s`.
DrawCutResult drawCut(Document& doc, ObjectId target, const CutSpec& s);
// DrawCut follow-up 2: drawCut's slow part (the cutter and its Booleans) as work for another thread that needs nothing of
// the document; drawCut afterwards reuses its results and only applies them. Empty when there is nothing slow to do first.
std::function<void()> drawCutWarmup(const Document& doc, ObjectId target, const CutSpec& s);

// The cutter made again from its changed recipe (EditCutters), the targets following. False with `why`.
bool rebuildCutter(Document& doc, ObjectId cutter, const CutSpec& s, std::string* why = nullptr);

// ApplyCutters: the target's Boolean layers baked (the stack up to its last Boolean layer collapsed); the cutters deleted
// when `deleteCutters` and no other stack uses them. Returns how many layers were baked; -1 with `why`.
int applyCutters(Document& doc, ObjectId target, bool deleteCutters, std::string* why = nullptr);

// ExtractCutter: the cutter of the target's Boolean layer `layer` (id or index) put on the Cutters layer as a cutter object
// of its own (its recipe copied when the original is still there). 0 with `why`.
ObjectId extractCutter(Document& doc, ObjectId target, const std::string& layer, std::string* why = nullptr);
// ExtractCutter Faces=...: the outer border of these faces as a closed curve on the Cutters layer (Shape=Custom takes it).
ObjectId extractFacesOutline(Document& doc, ObjectId target, const std::vector<int>& faces, std::string* why = nullptr);

// A target's cuts for get_object / modifiers: [{layer, op, cutter, mode, shape, depth ...}].
Info cutsInfo(const Document& doc, const Object& o);

// ---- card DCUT-LIST: the cutters as a list (the DrawCut panel's Cutters list, EditCutters' Cut= / Frame= / Name= /
// Duplicate / Delete, ApplyCutters Cutters=, MCP modifiers op=cutters) ------------------------------------------------------

// One cutter of the list: the object it cuts first (its target; 0: it cuts nothing, a cutter of its own), its recipe's
// mode and shape (empty without one), whether its frame (the cutter object) is shown and whether its cut is on.
struct CutterRow {
    ObjectId cutter = 0;
    ObjectId target = 0;
    std::string name, targetName;
    std::string mode, shape;
    bool shown = true;
    bool cutOn = true;
    bool selected = false;
};
// The cutters of `objects` (a cutter given stands for every cutter of what it cuts, so the list keeps its neighbours),
// or with no objects every cutter in the scene; grouped by target (in the order of their ids), each group in layer order,
// the cutters that cut nothing last. One pass over the objects.
std::vector<CutterRow> cutterRows(const Document& doc, const std::vector<ObjectId>& objects);
// The rows for get_object / MCP: [{cutter, name, target, mode, shape, shown, cut}].
Info cutterRowsInfo(const Document& doc, const std::vector<ObjectId>& objects);
// The cut turned on or off: every Boolean layer using the cutter (off: the objects as if not cut, the cutter kept); a
// Slice's or Inset's piece hidden while it is off. False with `why`.
bool setCutterCut(Document& doc, ObjectId cutter, bool on, std::string* why = nullptr);
// A copy of the cutter in place (its recipe, layer and look) that cuts what it cuts: a Boolean layer of its own right
// after the original's on the target (not on a Slice's or Inset's piece). The new cutter's id; 0 with `why`.
ObjectId duplicateCutter(Document& doc, ObjectId cutter, std::string* why = nullptr);
// The cutter deleted with its Boolean layers (and a Slice's or Inset's piece). False with `why`.
bool deleteCutter(Document& doc, ObjectId cutter, bool* removedPieces = nullptr, std::string* why = nullptr);
// Only this cutter's cut baked into what it cuts: its layer moved to the front of the stack and collapsed (refused when a
// layer before it would not give the same result in the other order: a deformation, or a Boolean of another kind). The
// cutter deleted when `deleteIt`, else kept (it then cuts nothing). False with `why`.
bool applyCutter(Document& doc, ObjectId cutter, bool deleteIt, std::string* why = nullptr);

// ---- card DCUT-3: the DrawCut panel (src/CommandOptionsPanel) with no DrawCut running ----------------------------------------

struct OptionState;
// What the panel shows: the next cut's defaults (cutter 0), or that cutter's recipe (EditCutters changes it), as the
// prompt's options (name, value, kind, choices).
std::vector<OptionState> drawCutPanelOptions(const Document& doc, ObjectId cutter);
// One of the next cut's defaults set as `Name=Value` would be typed while drawing (Mode, Shape, Depth, Fillet, Array,
// Mirror, Grid, Preview ...); "" when taken, else why not. Each DrawCut starts from these.
std::string setDrawCutDefault(const Document& doc, const std::string& key, const std::string& value);
// Back to the built-in defaults (tests).
void resetDrawCutDefaults();

}  // namespace dn

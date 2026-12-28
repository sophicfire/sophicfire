// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Interactive commands, independent of the UI.
//
// A command is a small state machine. The runner gives it inputs (a picked point, typed text,
// Enter or Escape); the command answers with the next prompt, or says it is done or cancelled.
// The UI only shows prompts, forwards inputs and draws the preview.

#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/GridSettings.h"
#include "core/Make2D.h"
#include "core/MeshReduce.h"
#include "core/PatchDrape.h"
#include "core/QuadRemesh.h"
#include "core/Smooth.h"
#include "core/SubDRelax.h"
#include "core/TextObject.h"
#include "core/Voxel.h"  // batch 18, voxel card: RgbaImage
#include "core/ViewImages.h"  // batch 19, views_windows card: ViewBitmap

namespace dn {

struct DisplayMesh;  // core/Meshing.h (Preview::Mesh)
struct DiagramSheet;  // core/Diagram.h (card 48B: CommandContext::diagramOut)

// A point of a curve's drawing, and whether it lies inside a box dragged in a viewport.
struct BoxSample {
    std::uint64_t object = 0;
    ON_3dPoint point;
    bool inside = false;
};

struct Input {
    // Curve: a curve picked in a viewport (when the prompt asks for one), with the point on it nearest the click.
    // Box: a box dragged while the prompt asks for a curve: the drawn points of every curve it reaches
    // (inside it or not), and whether it was a crossing box (dragged right to left) or a window.
    // Edge, Face: a surface's edge or face picked (when the prompt asks for one): `object` and `part` (its index).
    // Edges: the edges a box dragged over them took in (when the prompt asks for edges): `parts`.
    // Groups: the entries of Prompt::boxGroups a box took in (`parts`: (0, index)).
    // Stroke: a lasso or brush stroke dragged while the prompt asks for one (Prompt::stroke); the window has picked what it
    // took (docs/commands/select_lasso_brush.md), `part` says how many.
    // Drag (batch 15, terrain card, docs/commands/terrain.md): a brush pressed and dragged while the prompt asks for one
    // (Prompt::brushDrag): `part` 0 as the left button goes down, 1 for each move while it is held, 2 as it comes up; the
    // mouse ray in CommandContext::cursorRay, `point` the cursor's point on the construction plane.
    enum class Kind { Point, Text, Enter, Escape, Curve, Box, Edge, Face, Edges, Groups, Faces, Stroke, Drag };
    Kind kind = Kind::Enter;
    ON_3dPoint point = ON_3dPoint::UnsetPoint;  // world coordinates, for Kind::Point and Kind::Curve
    std::string text;                           // for Kind::Text, already trimmed
    std::uint64_t object = 0;                   // for Kind::Curve: the picked object's id (0: nothing there)
    std::vector<BoxSample> samples;             // for Kind::Box
    bool crossing = false;                      // for Kind::Box
    int part = -1;                              // for Kind::Edge and Kind::Face: the edge's or face's index
    // Card 58G (item 8): Kind::Curve given as a whole object by id (MCP send_input object=), not clicked at a point: the
    // point is only its start (or end); a command that reads where a curve was clicked (SketchRoof's gables) leaves it.
    static constexpr int kWholeObject = -2;
    std::vector<std::pair<std::uint64_t, int>> parts;  // for Kind::Edges / Kind::Faces: (object, edge or face index)

    static Input picked(const ON_3dPoint& p) { return {Kind::Point, p, {}, 0}; }
    static Input typed(std::string t) { return {Kind::Text, ON_3dPoint::UnsetPoint, std::move(t), 0}; }
    static Input enter() { return {Kind::Enter, ON_3dPoint::UnsetPoint, {}, 0}; }
    static Input escape() { return {Kind::Escape, ON_3dPoint::UnsetPoint, {}, 0}; }
    static Input pickedCurve(std::uint64_t id, const ON_3dPoint& at) { return {Kind::Curve, at, {}, id}; }
    static Input pickedEdge(std::uint64_t id, int edge, const ON_3dPoint& at)
    {
        Input in{Kind::Edge, at, {}, id};
        in.part = edge;
        return in;
    }
    static Input pickedFace(std::uint64_t id, int face, const ON_3dPoint& at)
    {
        Input in{Kind::Face, at, {}, id};
        in.part = face;
        return in;
    }
    static Input pickedGroups(const std::vector<int>& groups)
    {
        Input in{Kind::Groups, ON_3dPoint::UnsetPoint, {}, 0};
        for (int g : groups) in.parts.emplace_back(0, g);
        return in;
    }
    static Input pickedEdges(std::vector<std::pair<std::uint64_t, int>> parts)
    {
        Input in{Kind::Edges, ON_3dPoint::UnsetPoint, {}, 0};
        in.parts = std::move(parts);
        return in;
    }
    // Faces: the faces a box dragged over them took in (when the prompt asks for faces): `parts`.
    static Input pickedFaces(std::vector<std::pair<std::uint64_t, int>> parts)
    {
        Input in{Kind::Faces, ON_3dPoint::UnsetPoint, {}, 0};
        in.parts = std::move(parts);
        return in;
    }
    static Input box(std::vector<BoxSample> samples, bool crossing)
    {
        Input in{Kind::Box, ON_3dPoint::UnsetPoint, {}, 0};
        in.samples = std::move(samples);
        in.crossing = crossing;
        return in;
    }
};

// A preview shape: a polyline in world coordinates.
using PreviewPolyline = std::vector<ON_3dPoint>;

// A direction arrow drawn at a fixed size on screen (Dir); `size` scales it.
struct PreviewArrow {
    ON_3dPoint at;
    ON_3dVector dir;
    float size = 1;
};

// Curves and points a command calls attention to in one colour, drawn thick in front of everything (ShowEdges' naked
// edges and their ends).
struct PreviewMarks {
    std::vector<std::shared_ptr<const ON_Curve>> curves;
    std::vector<ON_3dPoint> dots;
    ON_Color color = ON_Color(230, 0, 140);
    float width = 3.2f;  // pixels; thinner for many short marks side by side (EdgeContinuity's hairs)
    bool dashed = false;  // card SDF-CUE: a stretch the model hides (an SDF face's frame behind the object)
    bool seams = false;   // card 77M: faces' own smooth seams: left out in the ink display modes, as the model's are
};

// What a command shows while the cursor moves: the result it would make, construction guides,
// the points already given, and a short reading for the status bar.
struct Preview {
    std::vector<PreviewPolyline> shapes;  // the would-be result (drawn solid)
    std::vector<PreviewPolyline> guides;  // reference lines, circles and arcs (drawn dashed)
    std::vector<ON_3dPoint> markers;      // points already entered (drawn as small circles)
    // Curves of the would-be result, drawn solid and kept smooth at any zoom (like `shapes`).
    std::vector<std::shared_ptr<const ON_Curve>> curves;
    // Draw `shapes` and `curves` highlighted (blue, thicker), e.g. a curve being reshaped by dragging
    // its control points, so it stands out from the curve as it was.
    bool highlight = false;
    // While this preview shows, draw these objects in their normal colour even if selected (the objects
    // being moved: the highlighted preview is where they are going, the originals stay quiet).
    std::vector<std::uint64_t> quiet;
    // Batch 18, sculpt card (docs/commands/sculpt.md, 修正 2026-11-17): these objects drawn with their polygon frame (a
    // mesh's face edges over its shaded faces; Sculpt's Frame).
    std::vector<std::uint64_t> frame;
    std::vector<PreviewArrow> arrows;     // direction arrows (Dir), a fixed size on screen
    std::vector<ON_3dPoint> dots;         // small ink dots, e.g. where curves start (Dir)
    std::string readout;                  // e.g. "12.50 mm", "90.00°", "×2.5000"
    // Areas tinted see-through (CurveBoolean's picked regions): each as its loops, outline and holes, filled even-odd.
    std::vector<std::vector<PreviewPolyline>> fills;
    std::vector<PreviewMarks> marks;
    // Short texts at points (the values of VariableFilletSrf's handles), boxed so they read over anything.
    std::vector<std::pair<ON_3dPoint, std::string>> labels;
    // Sketch drawing's cues (docs/commands/sketch_draw_infer.md): the inference marker, coloured guides, the axis plane
    // of the face under the cursor and the live dimension beside it.
    struct SketchCue {
        // Inference markers, a fixed size on screen. shape: 0 dot, 1 diamond, 2 square, 3 small diamond, 4 cross in a ring.
        struct Mark {
            ON_3dPoint at;
            int shape = 0;
            ON_Color color = ON_Color(40, 170, 60);
            std::string name;  // shown beside it ("Endpoint", "On Edge" ...)
        };
        std::vector<Mark> marks;
        // Lines in their own colour: dashed (an axis from the last point) or solid and thick (an edge it runs parallel to).
        struct Line {
            PreviewPolyline points;
            ON_Color color;
            bool dashed = true;
        };
        std::vector<Line> lines;
        // The world plane the face under the cursor (or the ground) lies in: 0 none, 1 XY (red-green), 2 XZ (red-blue,
        // a front face), 3 YZ (green-blue, a side face); a small icon of its two axes is drawn beside the cursor.
        int axisPlane = 0;
        ON_3dPoint cursor = ON_3dPoint::UnsetPoint;
        // The face under the cursor, tinted lightly in the colour of its plane (its loops, filled even-odd).
        std::vector<PreviewPolyline> tint;
        // The live dimension beside the cursor ("25.00 mm", "10.00 mm × 6.00 mm").
        std::string dimension;
    };
    std::optional<SketchCue> sketch;
    // ---- batch 16, fillet_drag card (docs/commands/fillet_drag.md): a handle to drag (FilletEdge's arrow): a line from
    // `base` to `tip` with an arrowhead at the tip pointing away from the base, and `text` boxed beside it; red when
    // `bad` (the size cannot be made).
    struct Handle {
        ON_3dPoint base = ON_3dPoint::UnsetPoint, tip = ON_3dPoint::UnsetPoint;
        std::string text;
        bool bad = false;
        bool active = false;  // batch 25D: the arrow a typed number goes to (a ring at its tip)
        // MTOOLS follow-up (a gizmo, e.g. DrawCut's cutting plane): how it looks and is picked. 0 the arrow above; 1 an arc
        // (`path` its points; picked along it); 2 a small square (`path` its corners; picked inside); 3 a gumball arrow
        // (a solid shaft from `base` through to `tip`, picked along it); 4 an area tinted see-through (`path` its corners;
        // picked inside, after every other handle); 5 a round grip at `tip` (dragged with object snaps). `color`: -1 the handles' blue, 0..2 the gumball's x, y, z, 3 ink,
        // 4 the red of what a cut takes away.
        int style = 0;
        int color = -1;
        std::vector<ON_3dPoint> path;
    };
    std::optional<Handle> handle;
    // ---- batch 25D, fillet_variable card (docs/commands/fillet_variable.md): more handles drawn as `handle` is
    // (FilletEdge Variable's arrows at the edges' ends and points; ChamferEdge TwoDistances' arrow along each face).
    std::vector<Handle> moreHandles;
    // ---- batch 18, voxel card (docs/commands/voxel.md, fix 2026-11-17): guides drawn with the model, hidden behind its
    // faces (VoxelEdit's base plate grid), not on top of everything as `guides` are.
    std::vector<PreviewPolyline> groundGuides;
    // ---- batch 18, balloon card, 修正 2026-11-17 (BalloonLab): round meshes shaded in their own colours, glossy as the
    // Balloon display mode draws them, in any view, hidden behind the model where it is in front.
    struct Mesh {
        std::shared_ptr<const DisplayMesh> mesh;
        ON_Color color = ON_Color(33, 143, 134);
        ON_Color line = ON_Color::UnsetColor;  // card 77M: its outline in the ink display modes (unset: ink)
    };
    std::vector<Mesh> meshes;
    bool empty() const
    {
        return shapes.empty() && guides.empty() && markers.empty() && curves.empty() && arrows.empty() && dots.empty() &&
               fills.empty() && marks.empty() && !sketch && !handle && moreHandles.empty() && groundGuides.empty() &&
               meshes.empty();
    }
};

// Guide helpers. arc: from `from` (a direction across `axis`) turning by `angle` radians.
PreviewPolyline arcGuide(const ON_3dPoint& center, const ON_3dVector& axis, const ON_3dVector& from, double radius,
                         double angle);
PreviewPolyline circleGuide(const ON_3dPoint& center, const ON_3dVector& axis, const ON_3dVector& from, double radius);
// "12.50 mm" in the document's unit.
std::string lengthText(const class Document& doc, double length, int decimals = 2);

struct OptionState {
    std::string name;   // what the user types, e.g. "BothSides"
    std::string value;  // shown after "=", e.g. "No"; empty for options without a value
    // Card 71F: the values an option with a fixed list takes (a node tool's choices), so 71C's panel offers them in a
    // drop-down; empty for the others.
    std::vector<std::string> choices = {};
    // Card OPT-CLICK (docs/commands/batch46_plan.md): what the option's value is, for commands whose options are
    // Name=Value parameters (Cloner, AddModifier, AddField ...). Clicking such an option on the command line (or typing its
    // name alone) does not type the name: Toggle gives Name=<the other of Yes/No>; Choice asks with a short prompt whose
    // options are `choices`; Number and Text ask for a typed value; Point asks for a clicked (snapped) or typed point. The
    // value is then given as Name=Value. Plain: the name is typed, as before (actions such as Remove or List, and every
    // command not marked).
    enum class Kind { Plain, Toggle, Choice, Number, Text, Point };
    Kind kind = Kind::Plain;
};

// Kinds of object a command's selection step takes (Prompt::selectKinds); clicks and boxes pass over the others.
enum SelectKind : unsigned {
    SelectCurves = 1u << 0,
    SelectPoints = 1u << 1,         // points and point clouds
    SelectSurfaces = 1u << 2,       // a brep of one face
    SelectPolysurfaces = 1u << 3,   // a brep of more faces
    SelectMeshes = 1u << 4,
    SelectAnnotations = 1u << 5,    // text, dimensions, leaders, dots, hatches
    // docs/commands/select_more.md (the selection filter's kinds):
    SelectBlocks = 1u << 6,          // block instances
    SelectSubD = 1u << 7,
    SelectClippingPlanes = 1u << 8,
    SelectLights = 1u << 9,
    SelectControlPoints = 1u << 10,  // shown control points (PointsOn); no object is of this kind
    SelectOthers = 1u << 11,         // anything not of the kinds above
    // SubD parts picked on their own (docs/commands/subd_select.md); no object is of these kinds.
    SelectSubDVertices = 1u << 12,
    SelectSubDEdges = 1u << 13,
    SelectSubDFaces = 1u << 14,
    SelectAnyKind = ~0u,
};
// Every kind of object (not the SubD parts): a filter without any of them picks only parts.
constexpr unsigned kObjectKinds = (1u << 12) - 1;
// Whether an object of this geometry is one of these kinds.
bool selectKindAllows(unsigned kinds, const ON_Geometry& g);

// The right-hand panel of a Generative command (EqualDistance ...; docs/commands/equal_distance.md, GenerativePanel): a row
// for each option worth a slider, a drop-down or a tick. The panel types the options ("Spacing=12"), so the command line,
// the panel and a command file all do the same; a row whose option the prompt does not show is hidden.
struct PanelSpec {
    struct Row {
        // Gallery: the choices as a grid of small pictures (Tracery's motifs), each typed as a Choice's is.
        enum class Kind { Slider, Choice, Toggle, Button, Gallery } kind = Kind::Slider;
        std::string option, label, tip;
        double lo = 0, hi = 100;      // the slider's ends
        double min = 0, max = 1e9;    // the number box's
        int decimals = 2;
        std::vector<std::string> choices = {};
        std::vector<std::string> names = {};  // the choices as people read them; empty: as they are typed
        // Slider: the word its option shows for "worked out by itself" (Auto, Cell ...): the slider's left end, typed as 0.
        std::string zero = {};
        // Gallery: one picture a choice: its lines, or (fill) its outlines and holes filled even-odd. Shared, as the spec
        // is made again at every prompt.
        struct Picture {
            std::vector<std::vector<ON_2dPoint>> lines;
            bool fill = false;
        };
        std::shared_ptr<const std::vector<Picture>> pictures = {};
    };
    std::string command, title, icon;  // icon: ":/assets/icons/....svg"
    std::vector<Row> rows;
    std::string hint;
    // The user, 2026-12-26: of the Generative tools only Differential Growth showed a panel at the click on its button; the
    // others showed nothing until an object was picked. The panel is there from the first prompt now and says:
    std::string about;  // what the tool makes, in a sentence or two (under the title, at every step)
    std::string step;   // what to do now, when it is not the panel's own values ("Step 1 of 2: click ... in a view")
    std::string done;   // the button's word at this step (empty: Done)
    bool ready = true;  // false: the button would do nothing yet (no curve picked): greyed
};

struct Prompt {
    std::string text;  // e.g. "Start of line"
    std::vector<OptionState> options;
    // The command is waiting for objects: clicks and boxes in the viewports select objects
    // (as when no command runs), and Enter finishes the selection.
    bool selectObjects = false;
    // With selectObjects: the kinds of object it takes (SelectKind bits); clicks and boxes pass over the others, so a
    // curve lying on a surface is picked and not the surface under it.
    unsigned selectKinds = SelectAnyKind;
    // The command is waiting for one curve: a click picks the curve under the cursor (as when
    // selecting) and the command receives it with the clicked point on it (Input::Kind::Curve).
    bool pickCurve = false;
    // The point being asked for lies on this (infinite) line: the cursor gives the point of the line
    // nearest the mouse ray in any view, e.g. a height above the construction plane. Snaps are moved
    // onto the line too.
    std::optional<ON_Line> constrainTo;
    // With constrainTo: more lines, and the cursor goes on whichever it is drawn out along (from the lines' starts) on
    // screen, so pulling that way picks the direction (ExtrudeSubD's open edges, docs/commands/subd_edit.md).
    std::vector<ON_Line> constrainOr;
    // The command is waiting for surface edges / faces: a click picks the one under the cursor and the
    // command receives it (Input::Kind::Edge / Kind::Face).
    bool pickEdges = false;
    bool pickFaces = false;
    // Card MOD-EDGES: with pickEdges / pickFaces, the edge or face a click would take is highlighted under the cursor
    // (ModifierParts).
    bool hoverParts = false;
    // Card 75F (F06): with pickEdges / pickFaces, the edges or faces taken are these objects' only: the highlight under the
    // cursor, a click and a box pass over the others' (ModifierParts: the object whose layer is being given its edges).
    // Empty: any object's.
    std::vector<std::uint64_t> partsOf;
    // With pickFaces: the faces wanted are a mesh object's faces (Input::Kind::Face / Faces give the mesh face's index),
    // not a surface's (ExtractMeshFaces).
    bool pickMeshFaces = false;
    // The command is waiting for a mesh object's edges / vertices (docs/commands/mesh_edge_edits.md): the one under the
    // cursor is highlighted, a click gives Input::Kind::Edge and a box Input::Kind::Edges, with `part` the topology
    // edge's (or vertex's) index in ON_Mesh::Topology().
    bool pickMeshEdges = false;
    bool pickMeshVertices = false;
    // While choosing points on one face (Split, Isocurve): unless a snap applies, the preview and a click
    // get the cursor's point on this face of this object (a click off the face is ignored).
    std::optional<std::pair<std::uint64_t, int>> hoverFace;
    // Points on any face (ExtractIsocurve): the preview gets the cursor's point on the face under it, with that face in
    // CommandContext::faceUnderCursor; a click gives Input::Kind::Face with the point (a snap's point when one applies).
    bool faceUnderCursor = false;
    // With faceUnderCursor: a click off every face gives an ordinary point (Input::Kind::Point: snapped, else on the
    // construction plane), and the preview gets that point too (Sketch drawing, docs/commands/sketch_face_model.md).
    bool pointOffFace = false;
    // Card CALL-SUBD (Callout, docs/commands/callout.md): with faceUnderCursor or pickEdges, a SubD's and a mesh's
    // faces (edges) are taken too, not only a polysurface's: the one nearest the viewer (an edge: nearest on screen).
    // A click gives Input::Kind::Face / Edge with `part` the SubD face's or edge's component id, or the mesh face's
    // index (a mesh edge: its topology edge's index); CommandContext::faceUnderCursor the same.
    bool subdMeshParts = false;
    // The second click of a double click is Enter, not a point (SketchPushPull: a double click repeats the last distance).
    bool doubleClickEnter = false;
    // Sketch drawing with its own inference (docs/commands/sketch_draw_infer.md): the window gives the mouse ray and the
    // pixel size (CommandContext::cursorRay, pixelSize), Ortho stays off (Shift locks the inference instead), and the
    // arrow keys with an empty command line are typed as LockX (right), LockY (left), LockZ (up) and LockOff (down).
    bool sketchInfer = false;
    // Batch 18, balloon card (docs/commands/balloon.md): the window gives the mouse ray (CommandContext::cursorRay) for
    // this point, as it does for sketchInfer, without the inference (BalloonTube's SnapToBalloons, BalloonBreak's pick).
    bool wantsRay = false;
    // With wantsRay: the ray alone is enough (Dim's line on a wall): over the sky, where it does not meet the construction
    // plane, the point given is one on the ray.
    bool rayEnough = false;
    // Points on any curve or surface edge (OrientOnCrv): the preview gets the cursor's point on the one under it, with
    // it in CommandContext::curveUnderCursor (edge index, or -1 for a curve object); a click gives Input::Kind::Edge
    // with the point (a snap's point when one applies). Objects in `notUnderCursor` are passed over.
    bool curveUnderCursor = false;
    std::vector<std::uint64_t> notUnderCursor;
    // With both curveUnderCursor and faceUnderCursor (Curvature): a curve object under the cursor wins, then a face,
    // then an edge; the context gets only the one taken.
    // Things a box dragged in a viewport can take in, each as its points (RemoveKnot's knots and knot lines). A window
    // takes those with all their points inside, a crossing box those with any. The command gets Input::Kind::Groups.
    std::vector<std::vector<ON_3dPoint>> boxGroups;
    // Without a snap, the cursor's point lies on the construction plane moved through this point (not on the
    // construction plane itself): moving something from a point off the plane (MoveEdge, MoveUntrimmedFace) the
    // cursor stays at that height, as when dragging.
    std::optional<ON_3dPoint> dragThrough;
    // Where Ortho measures from for this point (e.g. the centre of a rotation); unset: the last point given.
    std::optional<ON_3dPoint> orthoFrom;
    // The point is a place to click in, not a point to be exact about (CurveBoolean's regions): object snaps are off.
    bool noSnap = false;
    // With selectObjects: clicks and boxes pick the shown control points (PointsOn) as they do with no command running
    // (PointCloud Remove, docs/commands/toolbar_variants_1.md); the command reads Document::selectedPoints.
    bool pickPoints = false;
    // Ortho (or Shift held) makes this point the opposite corner of a square from orthoFrom (Rectangle, Box), instead
    // of keeping it in line with it.
    bool orthoSquare = false;
    // SubD parts (docs/commands/subd_select.md; bits: 1 vertices, 2 edges, 4 faces): the one under the cursor is
    // highlighted. With selectObjects a click (or box) adds the parts to Document::subdParts (objects are still picked
    // where no part is wanted); without it a click gives the part: Input::Kind::Edge / Kind::Face with `part` the
    // edge's or face's id, a vertex as Kind::Point with `object` and `part` set.
    unsigned subdParts = 0;
    // Lasso, SelBrush, SelBrushPoints (docs/commands/select_lasso_brush.md): a drag in a viewport draws a lasso (1) or a
    // brush stroke (2) whose round tip has a radius of `brushSize` pixels; `strokePoints`: the brush takes
    // shown control points only. The window picks what the stroke takes and gives Input::Kind::Stroke.
    int stroke = 0;
    double brushSize = 20;
    bool strokePoints = false;
    // ---- batch 13, select_keys_more card (docs/commands/select_keys_more.md): a click takes the shown control point
    // under it (SelControlPointRegion, Deselectconnectedpoints): Input::Kind::Point at the point, with `object` and
    // `part` (its index in controlPoints) set; 0 and -1 when no shown control point is there.
    bool pickControlPoint = false;
    // ---- batch 15, terrain card (docs/commands/terrain.md): TerrainSculpt and TerrainPaint's brush. A left press, drag and
    // release in a viewport gives Input::Kind::Drag (no clicks, boxes or snaps); the mouse ray follows the cursor in
    // CommandContext::cursorRay for the brush's circle; [ and ] with an empty command line are typed as BrushSmaller and
    // BrushLarger.
    bool brushDrag = false;
    // ---- batch 16, fillet_drag card (docs/commands/fillet_drag.md): a handle (FilletEdge's arrow) with its tip at `tip`,
    // pointing along `dir`: a left press on it (within a few pixels of the arrow) and the drag give Input::Kind::Drag
    // (`part` 0 down, 1 moving, 2 up) with the mouse ray in CommandContext::cursorRay and `point` an object snap's point
    // when one applies (else unset; objects in `skipSnaps` are not snapped to); presses elsewhere pick as the prompt asks.
    struct DragHandle {
        ON_3dPoint base;  // where the arrow starts (a press nearer this than the tip picks, as without the arrow)
        ON_3dPoint tip;
        ON_3dVector dir;
        std::vector<std::uint64_t> skipSnaps;
        // MTOOLS follow-up (a gizmo, e.g. DrawCut's cutting plane): how it looks and is picked. 0 the arrow above; 1 an arc
        // (`path` its points; picked along it); 2 a small square (`path` its corners; picked inside); 3 a gumball arrow
        // (a solid shaft from `base` through to `tip`, picked along it); 4 an area tinted see-through (`path` its corners;
        // picked inside, after every other handle); 5 a round grip at `tip` (dragged with object snaps). `color`: -1 the handles' blue, 0..2 the gumball's x, y, z, 3 ink,
        // 4 the red of what a cut takes away.
        int style = 0;
        int color = -1;
        std::vector<ON_3dPoint> path;
    };
    std::optional<DragHandle> dragHandle;
    // ---- batch 25D, fillet_variable card (docs/commands/fillet_variable.md): more handles like dragHandle; a press on the
    // i-th and its drag give Input::Kind::Drag as dragHandle's do, with `text` "arrow i" (dragHandle's come with `text`
    // empty).
    std::vector<DragHandle> moreHandles;
    // Tab with an empty command line types this (FilletEdge: "Type", between fillet and chamfer).
    std::string tabTyped;
    // ---- batch 18, differential_growth card (docs/commands/differential_growth.md): Space with an empty command line
    // types this instead (DiffGrowth: "Pause").
    std::string spaceTyped;
    // Knife (docs/commands/knife.md): Backspace with an empty command line types this instead of deleting the selection
    // ("Undo": the last point taken back).
    std::string backspaceTyped;
    // With pickEdges: the second click of a double click on an edge gives Input::Kind::Edge with `text` "chain" (the
    // edges tangent to it end to end are wanted too).
    bool edgeChains = false;
    // ---- batch 18, sculpt card (docs/commands/sculpt.md): Sculpt's brushes (with brushDrag). The window shows the brush
    // panel; Option + left drag and a right drag that starts on the object give Input::Kind::Drag too, with `text`
    // "invert" (a right drag elsewhere turns the view); with an empty command line 1-9 and 0 pick a brush (typed as
    // Brush=<name>), Shift + scroll changes the radius (BrushLarger / BrushSmaller).
    bool sculpt = false;
    // ---- batch 18, voxel card (docs/commands/voxel.md): with brushDrag, a right click (a press and release without
    // dragging, Enter elsewhere) comes as Input::Kind::Drag `part` 0 then 2 with `text` "right" at the press's place
    // (VoxelEdit: it removes a block); a right drag still turns the view.
    bool rightDrag = false;
    // ---- batch 18, balloon card, 修正 2026-11-17 (docs/commands/balloon.md): BalloonLab. With wantsRay, the window sends
    // every left press, move and release in a viewport as Input::Kind::Drag (`part` 0, 1, 2; `text` has "shift" when Shift,
    // Cmd or Ctrl is held, and "click" on a release that hardly moved), with the mouse ray and pixel size; the lab's single
    // keys (D E M V B J R H, Delete) with an empty command line and the mouse over a viewport are typed as its words, and
    // Undo / Redo go to it instead of the document.
    bool balloonLab = false;
    // ---- batch 18, folded_shell card (docs/commands/folded_shell.md, 修正 2026-11-17): the window shows FoldedShell's
    // panel (sliders for the options, Supports, Output, Run/Pause and Done; MainWindowFoldedShell.cpp, FoldedShellPanel).
    bool foldedShell = false;
    // ---- batch 27B (docs/commands/mcp_ai_modeling.md): a command that would run at once on a ready selection showed
    // this prompt instead, because options were typed with its name (CommandContext::optionsWaiting): the runner gives
    // it those options, then presses Enter, and it runs with them.
    bool enterAfterOptions = false;
    // ---- card OPT-CLICK: the options are Name=Value parameters. An option left Plain gets a kind from what it shows: with
    // `choices` a Choice, Yes/No a Toggle, a number a Number, another value Text; one with no value stays Plain (an action).
    bool valueOptions = false;
    // ---- docs/commands/equal_distance.md: a Generative command's panel, shown while this prompt is (GenerativePanel).
    std::shared_ptr<const PanelSpec> panel;
    // docs/commands/membrane.md: a command's name typed here starts that command (something is to be drawn first).
    bool startsCommands = false;
};

struct Step {
    enum class State { Continue, Done, Cancelled };
    State state = State::Continue;
    Prompt prompt;        // next prompt when Continue
    std::string message;  // one line for the command history; may be empty
};

// Text and EditText's window (docs/commands/text_leader_dot.md): the words (lines separated by '\n') and the letters'
// height; `heightShown`: the window offers the height (a text's, not a leader's or dot's).
struct AnnotationRequest {
    std::string text;
    double height = 2.5;
    bool heightShown = true;
    std::string title = "Text";
};

// ViewCaptureToFile / ViewCaptureToClipboard (docs/commands/iso_views_capture.md): the active viewport drawn again
// `width` x `height` (times `scale` in pixels), to the file at `path` or to the clipboard.
struct ViewCaptureRequest {
    int width = 0, height = 0;
    int scale = 1;
    bool transparent = false, grid = false, axes = false;
    bool clipboard = false;
    std::string path;
};

// What a command may use while it runs.
struct CommandContext {
    Document& doc;
    ON_Plane cplane = ON_xy_plane;  // construction plane of the active viewport
    // ---- batch 27B (docs/commands/mcp_ai_modeling.md): true during Command::start when options were typed with the
    // command's name ("ProjectToCPlane DeleteInput=No"). A command that runs at once on a ready selection shows its
    // prompt instead, with Prompt::enterAfterOptions, so the options are given before it runs.
    // Card 39Z: also true while those options are given one by one and more follow (the last one given with it false).
    bool optionsWaiting = false;
    // The Escape given is the user's key: a command with steps of its own may go one back. False: code ends the command
    // (another one starts, a file opens), and it must be cancelled at once.
    bool escapeKey = false;
    // ---- card CMDFIX2 (7): while a typed line's words are given to the command one by one (a command file, a macro,
    // run_command's line), how many words of the line follow the one given now; -1 when the input is not one of a line's
    // words (a click, a word typed alone at the prompt). Copy ends after its copy when its line has no more words.
    int lineWordsLeft = -1;
    std::optional<ON_3dPoint> lastPoint;  // last point entered in any command, for relative input
    // While the prompt asks for Prompt::faceUnderCursor: the object and face under the cursor for the preview, if any.
    std::optional<std::pair<std::uint64_t, int>> faceUnderCursor;
    // While the prompt asks for Prompt::curveUnderCursor: the object and edge (-1: the curve object itself) under it.
    std::optional<std::pair<std::uint64_t, int>> curveUnderCursor;
    // TextObject: asks for the text and its settings (the window shows its dialog); nothing when cancelled.
    std::function<std::optional<TextRequest>()> askText;
    // Card 39M2c: the letters' outlines for settings given as options (no window); without it TextObject's options are refused.
    std::function<std::optional<TextRequest>(const TextGiven&)> makeText;
    // Text, EditText: asks for the words in a window, starting from the request; nothing when cancelled. Without it
    // they are typed on the command line.
    std::function<std::optional<AnnotationRequest>(const AnnotationRequest&)> askAnnotation;
    // Make2D: how a viewport sees the model: the active one (""), or the one named so ("Perspective"); nothing when
    // there is none.
    std::function<std::optional<Make2DView>(const std::string& name)> viewNamed;
    // CPlane (docs/commands/cplane.md): sets the active viewport's construction plane (the old one kept on its history),
    // and steps back (-1) or forward (+1) on that history (false when there is nothing there).
    std::function<void(const ON_Plane&)> setCPlane;
    std::function<bool(int step)> stepCPlane;
    // View commands (docs/commands/view_navigation.md): asks the window to do `op` to the active viewport ("undoview",
    // "zoomfactor" with `value`, "setview:World Top", "tool:pan" ...); false when it could not.
    std::function<bool(const std::string& op, double value)> viewAction;
    // Fits the active viewport to a box (ShowEdges' Zoom).
    std::function<void(const ON_BoundingBox&)> zoomTo;
    // Shows a long text in a window the words can be copied from (What); without it the text goes on the command line.
    std::function<void(const std::string& title, const std::string& text)> showText;
    // ViewCapture: the active viewport's size in pixels (0 x 0 when none); the capture done (empty, or why not); a file
    // to save the picture in, asked for in a window (nothing when cancelled; without it the name is typed).
    std::function<std::pair<int, int>()> viewSize;
    std::function<std::string(const ViewCaptureRequest&)> viewCapture;
    std::function<std::optional<std::string>(const std::string& suggested)> askImageFile;
    // SelBoundary, SelRectangular ... (docs/commands/area_select.md): true while Cmd is held, so what they find is taken
    // out of the selection instead of added; without it they add.
    std::function<bool()> deselectHeld;
    // SketchPushPull (docs/commands/sketch_push_pull.md): true while the key that keeps the start face is held (Ctrl, or
    // Option); without it the command's KeepFace option decides.
    std::function<bool()> keepHeld;
    // Sketch drawing (docs/commands/sketch_draw_infer.md): the mouse ray through the cursor (from the viewer) in the
    // viewport the cursor is in, and the size of one screen pixel there at a point (model units); unset: not known (typed
    // input, tests). lockHeld: true while Shift is held (the inference shown stays locked).
    std::optional<ON_Line> cursorRay;
    std::function<double(const ON_3dPoint&)> pixelSize;
    // With cursorRay (Dim, docs/commands/dim_linear.md): the way that viewport looks, and whether the cursor's point is an
    // object snap's (else it is only where the ray meets the construction plane).
    std::optional<ON_3dVector> cursorLook;
    bool cursorSnapped = false;
    bool cursorLoose = false;     // snapped anywhere along something (Near), not to a point of it
    bool cursorParallel = false;  // a parallel view: the ray has no start
    std::function<bool()> lockHeld;
    // Sketch tools (docs/commands/sketch_edit_tools.md, sketch_groups_paint.md): the modifier keys held now (HeldKey bits:
    // SketchEraser's Shift and Ctrl, SketchMove's copy, SketchPaint's sample and replace); without it none are.
    enum HeldKey : unsigned { HeldShift = 1, HeldControl = 2, HeldOption = 4, HeldCommand = 8 };
    std::function<unsigned()> heldKeys;
    unsigned held() const { return heldKeys ? heldKeys() : 0u; }
    // NamedView (docs/commands/named_views.md): the active viewport's view as a 3dm view with a small picture of it
    // (PNG); and a saved one put on the active viewport (over 0.3 s when `animate`). False when there is no viewport.
    std::function<bool(const std::string& name, ON_3dmView& view, std::vector<unsigned char>& thumbnail)> currentView;
    std::function<bool(const ON_3dmView& view, bool animate)> restoreView;
    // NamedCPlane Import: a 3dm file to read, asked for in a window (nothing when cancelled; without it the name is
    // typed).
    std::function<std::optional<std::string>()> askModelFile;
    // Smooth (docs/commands/smooth_softmove.md): asks for the settings in a window starting from `start`, calling `changed`
    // whenever they change (the preview follows); nothing when cancelled. Without it they are options on the command line.
    std::function<std::optional<SmoothSettings>(const SmoothSettings& start, std::function<void(const SmoothSettings&)> changed)>
        askSmooth;
    // SubDRelax (docs/commands/subd_stitch_relax.md): its options in a window starting from `start`, calling `changed` on
    // each change (the preview follows); nothing when cancelled. Without it they are options on the command line.
    std::function<std::optional<RelaxOptions>(const RelaxOptions& start, std::function<void(const RelaxOptions&)> changed)>
        askRelax;
    // Clipping planes (docs/commands/clipping_planes.md): the active viewport, as an index into Document::viewportIds()
    // (unset: the second, Perspective, as the window opens).
    std::function<int()> activeViewport;
    // ReduceMesh (docs/commands/mesh_reduce_trim.md): asks for the target in a window starting from `start` (`faces`: how
    // many the selected meshes have), calling `changed` on each change (the preview follows); nothing when cancelled.
    // Without it the target is an option on the command line.
    std::function<std::optional<ReduceRequest>(const ReduceRequest& start, long faces, std::function<void(const ReduceRequest&)> changed)>
        askReduce;
    // The selection filter (docs/commands/select_more.md): the window's (the kinds clicks and boxes may take, SelectKind
    // bits), changed, and its panel shown. Without them SelectionFilter keeps a filter of its own (tests).
    std::function<unsigned()> selectionFilter;
    std::function<void(unsigned)> setSelectionFilter;
    std::function<void()> showSelectionFilter;
    // Cameras (docs/commands/camera_views.md): the active viewport's camera; nothing when there is no viewport. The
    // camera commands change it through viewAction ("lens", "placecamera:x,y,z,x,y,z" ...).
    struct CameraInfo {
        bool perspective = false;
        ON_3dPoint eye = ON_3dPoint::UnsetPoint, target = ON_3dPoint::UnsetPoint;
        double lens = 50, roll = 0;
        bool twoPoint = false, locked = false;
    };
    std::function<std::optional<CameraInfo>()> cameraInfo;
    // Card grid_snap (docs/commands/grid_snap.md): the active viewport's grid and the snapping switches, and set them
    // (`allViewports`: the grid goes to every model viewport). Without them the grid commands find no viewport and a
    // dragged size keeps its own steps.
    std::function<std::optional<GridSnapState>()> gridSnapState;
    std::function<void(const GridSnapState&, bool allViewports)> setGridSnapState;
    // The step a dragged size keeps to while Grid Snap is on (0 when it is off or not known).
    double gridSnapStep() const
    {
        const auto s = gridSnapState ? gridSnapState() : std::nullopt;
        if (!s || !s->gridSnap) return 0;
        return s->page ? s->pageSnap : s->grid.snapSpacing;
    }
    // Layer tools (docs/commands/layer_tools.md): the layer picked in the Layers panel (-1: none), the panel asked to
    // highlight and show these layers (HighlightObjectLayers), and the layer states window shown (LayerStateManager).
    // Without them the commands work on the current layer and answer on the command line.
    std::function<int()> panelLayer;
    std::function<void(const std::vector<int>&)> highlightLayers;
    std::function<void()> showLayerStates;
    // Heightfield (docs/commands/surface_patch_drape.md): a picture to open, asked for in a window (nothing when cancelled;
    // without it the file's name is typed), and a picture file read as grey values (nothing when it cannot be read).
    std::function<std::optional<std::string>()> askImageToOpen;
    std::function<std::optional<GrayImage>(const std::string& path)> readImage;
    // QuadRemesh (docs/commands/remesh_ngons.md): its settings in a window starting from `start` (`faces`: how many the
    // selected objects' meshes have), calling `changed` when Preview is pressed (the preview follows); nothing when
    // cancelled. Without it the settings are options on the command line.
    std::function<std::optional<QuadRemeshSettings>(const QuadRemeshSettings& start, long faces,
                                                    std::function<void(const QuadRemeshSettings&)> changed)>
        askQuadRemesh;
    // Long work (QuadRemesh, ShrinkWrap): how far it has got (0..1) and what it is doing, shown with a way to stop;
    // false when the user stopped it. Without it the work runs to the end.
    std::function<bool(const std::string& what, double fraction)> progress;
    // ---- Card tools_files (docs/commands/tools_files.md): Repeat's switch, set by the runner: -1 turns it over, 0 off,
    // 1 on; returns whether it is on now.
    std::function<bool(int)> repeatMode;
    // ---- batch 18, voxel card (docs/commands/voxel.md): a picture file read in colour (VoxelFromImage; nothing when it
    // cannot be read). The window to ask for it is askImageToOpen.
    std::function<std::optional<RgbaImage>(const std::string& path)> readColourImage;
    // ---- Batch 19 (docs/commands/solid_split_transform.md). RemapCPlane: the model viewports' names, and the construction
    // plane of one by name (nothing when there is no such viewport). Gumball: its switch and alignment (0 Object, 1 CPlane,
    // 2 World), read and set. MPlane: "attach" the active viewport's construction plane to object `id`, "detach" it, or
    // "update" (attach again where it is now); the answer is the line to show (empty: it could not). Without them the
    // commands say there is no viewport.
    std::function<std::vector<std::string>()> viewportNames;
    std::function<std::optional<ON_Plane>(const std::string& name)> viewportCPlane;
    struct GumballState {
        bool on = true;
        int align = 0;
    };
    std::function<GumballState()> gumballState;
    std::function<void(const GumballState&)> setGumballState;
    std::function<std::string(const std::string& op, std::uint64_t id)> mplane;
    // ---- Batch 19, views_windows card (docs/commands/views_windows.md): the active viewport's background bitmap, read
    // and set (nothing: removed; false when there is no viewport), and where that viewport shows a point (pixels from its
    // top left; nothing when there is no viewport or the point is behind its camera).
    std::function<std::optional<ViewBitmap>()> viewBitmap;
    std::function<bool(const std::optional<ViewBitmap>&)> setViewBitmap;
    std::function<std::optional<ON_2dPoint>(const ON_3dPoint&)> toScreen;
    // ---- Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): Hyperlink's Open, in the system's
    // browser or mail program; false when it could not (or there is no window).
    std::function<bool(const std::string& url)> openUrl;
    // ---- Batch 22, node player card (docs/commands/nodes.md): a file to open, asked for in a window titled `title`
    // showing files ending in `extension` (".dnnodes"); nothing when cancelled. Without it the path is typed.
    // Card 58A: `extension` may list several (".mid *.midi *.xml"); fileOpenPattern gives the dialog's pattern, and only
    // node files (fileIsNodeGraph) are offered as "Node graphs".
    std::function<std::optional<std::string>(const std::string& title, const std::string& extension)> askFileToOpen;
    static std::string fileOpenPattern(const std::string& extension) { return "*" + extension; }
    static bool fileIsNodeGraph(const std::string& extension) { return extension == ".dnnodes" || extension == ".sftool"; }
    // ---- Batch 23, card F (docs/commands/subd_nodes_tiles.md): TileFaces' tile picker (the built-in and saved units with
    // their pictures), opened on `current`; the unit's name, nothing when cancelled. Without it the name is typed.
    std::function<std::optional<std::string>(const std::string& current)> askTile;
    // ---- Batch 23, bricks card (docs/commands/bricks.md): a table in a window (BricksParts' parts list): its title, column
    // titles, rows and the text its Copy button puts on the clipboard (CSV). Without it the command uses showText.
    std::function<void(const std::string& title, const std::vector<std::string>& columns,
                       const std::vector<std::vector<std::string>>& rows, const std::string& copyText)>
        showTable;
    // ---- Batch 29B (docs/commands/mcp_ai_round3.md): shows one of the window's panels by its command's name
    // ("MeshRepair"); without it (tests, no window) nothing is shown.
    std::function<void(const std::string& name)> showPanel;
    // ---- Batch 31C (docs/commands/ai_native_plan_check.md): true while an AI client (MCP, run_script) or played lines
    // (a macro, a command file) drive the command. A command that would ask in a window (ReduceMesh, Smooth, a file
    // chooser ...) then works from its options and the command line instead: the window would wait for a person.
    std::function<bool()> scripted;
    // Callout (card 39I): the active viewport's camera, eye and target (kept with a callout); without it none.
    std::function<void(ON_3dPoint& eye, ON_3dPoint& target)> cameraNow;
    // ---- Card 48B (docs/commands/proportions.md): a diagram sheet shown in a window (`path` empty) or written to a file
    // (.svg, .png, .pdf); empty when done, else why not. Without it (tests) a command writes .svg itself and shows nothing.
    std::function<std::string(const DiagramSheet& sheet, const std::string& title, const std::string& path)> diagramOut;
    // ---- Card 47F (docs/commands/tracery.md section 17): a tracery plate's frames (the SVG after each replay stage, the
    // whole plate last), their captions and the frame shown first, in a window with a step slider (`path` empty) or that
    // frame written to a file (.svg, .png); empty when done, else why not. Without it a command writes .svg itself.
    std::function<std::string(const std::vector<std::string>& frames, const std::vector<std::string>& captions, int at, const std::string& title,
                              const std::string& path)>
        plateOut;
    bool windows() const { return !scripted || !scripted(); }
};

class Command {
public:
    virtual ~Command() = default;
    virtual const char* name() const = 0;
    // Whether the command's changes form an undo step (Undo and Redo themselves do not).
    virtual bool recordsUndo() const { return true; }
    // args: option text from a menu or macro, e.g. "Vertical to CPlane"; may be empty.
    virtual Step start(CommandContext& ctx, const std::string& args) = 0;
    // Card 75F (F09): the words after the name on a line (a command file, run_command, typed whole) are this command's own
    // arguments, read by start() (ModifierParts <object> <layer> <parameter>), not inputs given to it one by one.
    virtual bool takesArguments() const { return false; }
    virtual Step input(CommandContext& ctx, const Input& in) = 0;
    // Geometry of the command's own work in progress that object snaps may use (for example the
    // vertices and segments of a polyline being drawn). Each entry is a point chain.
    virtual std::vector<PreviewPolyline> snapTargets() const { return {}; }
    // The same, as curves (for work in progress that has arcs).
    virtual std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const { return {}; }
    // What to draw while the cursor is at `cursor` (world coordinates).
    virtual Preview preview(const CommandContext&, const ON_3dPoint& /*cursor*/) const { return {}; }
    // Work the command runs in the background (FilletEdge's preview while dragging): asked a few times a second by the
    // window; true when something new is ready to show (the preview is then drawn again), with a line for the history
    // in `message` when there is one to say.
    virtual bool poll(std::string& /*message*/) { return false; }
    // ---- batch 18, remesh_retopo card (docs/commands/remesh_retopo.md): background work that ends the command
    // (VoxelRemesh's long runs): asked right after poll; a step when the work is over (Done or Cancelled, applied as if
    // it came from input), nothing while it goes on.
    virtual std::optional<Step> pollStep(CommandContext&) { return std::nullopt; }
    // Batch 29A (docs/commands/mcp_ai_round3.md): what to say when words follow on a line after the command has ended
    // (a script line, MCP's run_command): how to do what they likely meant ("Layer New Walls": Layer only lists).
    virtual std::string wordsAfterEnd() const { return {}; }
    // Card 71F (docs/commands/batch71_blender_unreal.md): the options a run that is done used, with their values (and
    // choices), for 71C's adjust panel when no prompt showed them (a node tool run at once on the objects selected
    // first). Asked as the run ends; empty for commands whose prompts show their options.
    virtual std::vector<OptionState> valuesUsed() const { return {}; }
    // docs/commands/membrane.md: another command (`by`) starts while this one runs. A step to end with (Done keeps the
    // work); nothing: cancelled, as ever.
    virtual std::optional<Step> interrupted(CommandContext&, const std::string& /*by*/) { return std::nullopt; }
    // Asked after that: told each time a later command has ended, gives what to start this one with again ("": not yet;
    // "-": no more). Empty: it does not come back.
    using ComeBack = std::function<std::string(const Document&)>;
    virtual ComeBack comesBack(const Document&) const { return {}; }
};

// Creates a command by typed name (case-insensitive); nullptr if DNURBS does not implement it.
std::unique_ptr<Command> createCommand(const std::string& name);
std::vector<std::string> implementedCommands();

// A command made known from its own file, at start-up: `DN_COMMAND("EndBulge", EndBulgeCommand())` at the bottom of
// EndBulgeCommand.cpp (outside any namespace, or inside dn). New commands register this way, so adding one touches no
// shared file (the long table in CommandTable.cpp holds the older ones). The core library is linked whole, so the line
// is never dropped by the linker. False when the name is taken already.
bool registerCommand(const char* name, std::function<std::unique_ptr<Command>()> make);
// Card 71F (docs/commands/batch71_blender_unreal.md): commands made while the program runs (node graphs saved as tools,
// core/NodeTools.h): `make` is asked by createCommand after the built-in commands (null: not one of them), `names` lists
// them for implementedCommands.
void setRuntimeCommands(std::function<std::unique_ptr<Command>(const std::string&)> make, std::function<std::vector<std::string>()> names);
// Whether `name` is one of those (the built-in ones win).
bool isRuntimeCommand(const std::string& name);

}  // namespace dn

#define DN_COMMAND_JOIN2(a, b) a##b
#define DN_COMMAND_JOIN(a, b) DN_COMMAND_JOIN2(a, b)
#define DN_COMMAND(NAME, ...)                                                                                          \
    namespace {                                                                                                        \
    [[maybe_unused]] const bool DN_COMMAND_JOIN(dnCommandRegistered, __LINE__) =                                       \
        ::dn::registerCommand(NAME, [] { return std::unique_ptr<::dn::Command>(new __VA_ARGS__); });                   \
    }

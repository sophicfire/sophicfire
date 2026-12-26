// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sculpting (docs/commands/sculpt.md, batch 18): brushes that push, pull, smooth and pinch the points of meshes (their
// vertices), SubDs and NURBS surfaces / polysurfaces (their control points: the result stays a SubD or NURBS), and the
// mask that keeps points from moving. The brushes' feel follows the user's own DONG CLAY, written again here.
//
// How it works: an object is read into a SculptNet: its points P (mesh vertices welded where they share a place, SubD
// control vertices, surface control points welded across seams and joined faces), the place each shows on the surface S
// (a mesh vertex itself, a SubD vertex's limit point, a control point's Greville point on its surface), a net of faces
// over them (for normals, neighbours and finding the point under the mouse), and the mask. A dab measures distances
// from S, moves P, and the object is made again from P.

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// ---------------------------------------------------------------- the mask (the API other commands use)
//
// One value per point, 0 (free) to 1 (fully masked: brushes leave it where it is):
//   mesh:  per vertex, by its index in ON_Mesh::m_V;
//   SubD:  per control vertex, in the order of the vertices' ids (the order of subdControlPoints);
//   brep:  per face, its NURBS form's control points in the order i + j * CVCount(0), face after face.
// It is kept on the geometry as DNURBS user data (copied with it, saved in the 3dm; Rhino keeps it unread and the shape
// is the same). A SubD's is kept by vertex id, so it survives SubD edits that add vertices (those come free).
// VoxelRemesh's KeepMask (docs/commands/remesh_retopo.md) reads it with sculptMask and writes the new mesh's with
// setSculptMask.

// The mask; empty when the geometry has none, or it no longer fits (another command added or took away points).
std::vector<float> sculptMask(const ON_Geometry& g);
// How many values a mask of this geometry has (0: it cannot have one).
size_t sculptMaskSize(const ON_Geometry& g);
// Puts the mask on the geometry; an empty or all-zero mask takes it off. False when the size does not fit.
bool setSculptMask(ON_Geometry& g, const std::vector<float>& mask);
// Whether it has a mask with any point masked.
bool hasSculptMask(const ON_Geometry& g);
// The places of a mask's values, in sculptMask's layout: a mesh's vertices, a SubD's vertices' limit points, a face's
// control points' Greville points on the face.
std::vector<ON_3dPoint> sculptMaskPoints(const ON_Geometry& g);
// VoxelRemesh's KeepMask (docs/commands/remesh_retopo.md): `to` gets a mask where each of its points takes the value of
// the nearest point of the `from` pieces (0 on a piece without a mask). Nothing happens when none of them has a mask;
// returns whether `to` now has one.
bool transferSculptMask(const std::vector<const ON_Geometry*>& from, ON_Geometry& to);
// The pieces to draw an object with its mask shown dark (the viewport, while drawing shaded): the unmasked faces (colour
// unset: the object's own) and the masked ones (dark grey). Empty when it has no mask. Made once per geometry.
std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> sculptMaskPieces(const std::shared_ptr<const ON_Geometry>& g);

// ---------------------------------------------------------------- brushes and settings

// The last four are the hard-surface brushes (docs/commands/sculpt_ai.md, card SCULPT-AI-H): Trim cuts what stands above
// the stroke's plane and leaves what lies below; Polish presses a face onto the plane that fits it and cuts what else
// stands above that plane, so two polished faces meet in a hard edge; Line cuts a narrow V groove of a given depth and
// width; Planar presses everything under the brush onto the stroke's plane.
enum class SculptBrush { Clay, Standard, Inflate, Crease, Flatten, Move, Smooth, Pinch, SnakeHook, Twist, Mask, Trim, Polish, Line, Planar };
constexpr int kSculptBrushCount = 15;
const char* sculptBrushName(SculptBrush b);
std::optional<SculptBrush> sculptBrushNamed(const std::string& name);  // case-insensitive, a prefix of 2+ letters will do

// Falloff: how a brush's effect fades from its middle (1) to its rim (0). Brush: each brush's own curve (DONG CLAY's);
// the others put one curve on every brush.
enum class SculptFalloff { Brush, Smooth, Linear, Sharp, Flat };
const char* sculptFalloffName(SculptFalloff f);
std::optional<SculptFalloff> sculptFalloffNamed(const std::string& name);

// Strength: 1 to this (100 was too weak for big changes; the user, 2026-11-17).
constexpr double kSculptMaxStrength = 500;

struct SculptSettings {
    SculptBrush brush = SculptBrush::Clay;
    double radius = 0;       // model units; 0: worked out from the first object (a tenth of its size)
    double strength = 50;    // 1 to kSculptMaxStrength
    SculptFalloff falloff = SculptFalloff::Brush;
    bool invert = false;     // the brush works the other way (Option / Alt turns it round for one stroke)
    bool symX = true, symY = false, symZ = false;  // mirrored across the YZ / XZ / XY plane
    // Whose planes: the world's (through the origin), the construction plane's, or the object's own (through its bounding
    // box's centre, along its own frame: the world's axes until it is rotated; the user, 2026-11-17).
    enum class SymmetryFrame { World, CPlane, Object };
    SymmetryFrame symFrame = SymmetryFrame::World;
    bool lazy = false;       // LazyMouse: the brush's tip trails the cursor
    double lazyAmount = 0.8;  // how far behind (0 to 0.99)
    double spacing = 0.15;   // dabs along a stroke, as a part of the radius
    double edgeLength = 0;   // SculptSubdividePatch: edges longer than this are split (0: a sixth of the radius)
    // Remesh inside Sculpt (the user, 2026-11-17: the remesh tools in Sculpt): each object voxel-remeshed at this many
    // voxels along the longest side of all of them together (one voxel size for all), the mask carried over.
    int remeshResolution = 128;
    // The polygon frame (the user, 2026-11-17): the sculpted meshes' face edges drawn over them (Shift+F, the panel).
    bool frame = false;
    // Dynamic topology (the user, 2026-11-18: SnakeHook adding faces while it pulls): on a mesh, SnakeHook splits the edges
    // under the brush longer than 1.5 x `detail` and collapses those shorter than half of it, so what it pulls out keeps
    // about the same face size. `detail` 0: each object's own (its mean edge length when Sculpt took it, at most half the
    // radius).
    bool dynTopo = true;
    double detail = 0;
    // Card SCULPT-AI-H: dynamic topology for the brushes that build up or cut as well (Clay, Standard, Inflate, Crease,
    // Trim, Line), not SnakeHook alone; off unless asked (DynamicTopology=All), since it changes a mesh's faces.
    bool dynTopoAll = false;
    // Polish: a point belongs to the face being polished when its normal is within this many degrees of the face's.
    double polishAngle = 35;
};

// The settings Sculpt and SculptSubdividePatch remember while DNURBS runs (the brush panel shows and sets them through
// typed options).
SculptSettings& rememberedSculpt();

// ---------------------------------------------------------------- the working net

struct SculptBvh;

struct SculptNet {
    enum class Kind { Mesh, SubD, Brep } kind = Kind::Mesh;
    std::vector<ON_3dPoint> P;    // the points the brushes move
    std::vector<ON_3dPoint> S;    // where each shows on the surface
    std::vector<ON_3dVector> N;   // the surface's normal there (unit)
    std::vector<float> mask;      // 0..1 per point
    std::vector<std::array<int, 4>> faces;  // over the points; a triangle has d = -1
    std::vector<int> ringStart, ringEnd, ring;  // neighbours of point i: ring[ringStart[i] .. ringEnd[i])
    std::vector<int> faceStart, faceEnd, faceOf;  // faces round point i, the same way
    // (Dynamic topology appends a changed point's lists at the end and points its start and end there; the lists it left
    // behind are this many entries of faceOf, made compact again when there are many.)
    size_t adjacencyWaste = 0;
    // Back to the object: mesh: the points' vertices (vertexPoint: m_V index -> point); SubD: the vertex ids in point
    // order; brep: per face, its control points' point (index i + j * nu) and the grid's size.
    std::vector<int> vertexPoint;
    std::vector<unsigned> subdIds;
    struct FaceGrid {
        int nu = 0, nv = 0;
        std::vector<int> point;
    };
    std::vector<FaceGrid> grids;
    std::vector<ON_3dVector> faceN;          // each face's normal (unit; zero when it has no area)
    std::vector<int> vfStart, vf;            // mesh: the faces round each vertex of m_V (for its own normal)
    std::shared_ptr<SculptBvh> bvh;
    double size = 1;  // the box's diagonal, as it was read
    bool empty() const { return P.empty(); }
};

// Reads an object's geometry; nothing when it cannot be sculpted (a curve, a face that has no NURBS form ...).
std::optional<SculptNet> sculptNetOf(const ON_Geometry& g, bool withTree = true);
// Roadmap 15 (entering Sculpt on millions of faces): the net read without the tree its brushes find faces by
// (withTree = false), and the tree built then. Between the two the net may be read on another thread (its edge runs are
// worked out there while the tree is built here); nothing may ask the net for a face or a point near a place before the
// tree is there.
void sculptBuildTree(SculptNet& net);
// The geometry made again from the net's points and mask, starting from `g` (the object as it was read, or as it was
// last made: same kind and points). A mesh keeps its faces and gets new normals where points moved; a SubD its net and
// creases; a brep its faces' degrees, knots and weights, its trims and its joins. Null when it cannot be made (a trimmed
// face's edges could not be made again).
std::unique_ptr<ON_Geometry> sculptRebuild(const ON_Geometry& g, const SculptNet& net, const std::vector<int>* moved = nullptr);
// A mesh's vertices that change when these points move (their own and their neighbours, whose normals change).
std::vector<int> sculptMeshVertices(const SculptNet& net, const ON_Mesh& m, const std::vector<int>& moved);
// Puts the net's points and normals on these vertices of a mesh (the one the net was read from, or a copy), in place;
// the mask too when `mask`.
void sculptUpdateMesh(ON_Mesh& m, const SculptNet& net, const std::vector<int>& vertices, bool mask);
// The normals and surface places worked out again: all of them, or those round the moved points (for a mesh the places
// are the points; a SubD and a brep read them again from the made geometry `made` when given).
void sculptRefresh(SculptNet& net, const std::vector<int>* moved = nullptr, const ON_Geometry* made = nullptr);
// The nearest place the ray meets the net's surface (S), with the face; nothing when it misses.
// Roadmap 15, item 4: the mesh shown while a stroke moves it. Its bounding box is kept by the sculpt: it grows by the
// points each move changed, instead of being found again from every vertex (a pass over the whole mesh at each move,
// once for the document and once for the view: at eight million faces most of a move's time). While a stroke runs the
// box may be larger than the mesh (a point pushed inwards leaves it as it was); exact() at the stroke's end has it found
// from the vertices again. In every other respect an ON_Mesh; a copy of it is a plain ON_Mesh.
class SculptLiveMesh : public ON_Mesh {
public:
    explicit SculptLiveMesh(const ON_Mesh& m) : ON_Mesh(m), m_liveBox(m.BoundingBox()) {}
    // The box of the mesh this one was brought up to date from; then the points changed since are added.
    void startFrom(const ON_BoundingBox& box) { m_liveBox = box; }
    void grow(const ON_3dPoint& p)
    {
        if (m_liveBox.IsNotEmpty()) m_liveBox.Set(p, true);
    }
    void exact() const { m_liveBox = ON_BoundingBox::UnsetBoundingBox; }
    bool GetBBox(double* boxmin, double* boxmax, bool bGrowBox = false) const override;

private:
    mutable ON_BoundingBox m_liveBox;
};

struct SculptHit {
    ON_3dPoint point;
    ON_3dVector normal;
    double t = 0;  // along the ray (0 at its start, 1 at its end)
};
std::optional<SculptHit> sculptRayHit(const SculptNet& net, const ON_Line& ray);
// The points whose S lie within `radius` of `c`.
std::vector<int> sculptPointsNear(const SculptNet& net, const ON_3dPoint& c, double radius);
// The bounding volumes made again after points moved (all, or those round `moved`).
void sculptRefit(SculptNet& net, const std::vector<int>* moved = nullptr);
// The place on the net's surface (its faces over S) nearest `p`: the point, the face's normal there, how far, and the
// triangle of points it lies in with its weights on them (so the same place can be found again after they moved).
// Nothing for an empty net. (SculptStroke, docs/commands/sculpt_ai.md: points given in model coordinates.)
struct SculptNearest {
    ON_3dPoint point;
    ON_3dVector normal;
    double distance = 0;
    int face = -1;
    std::array<int, 3> corner{-1, -1, -1};
    std::array<double, 3> weight{0, 0, 0};
};
std::optional<SculptNearest> sculptClosest(const SculptNet& net, const ON_3dPoint& p);
// A copy with a tree of its own (a plain copy shares the tree, so working on one would spoil the other's).
SculptNet sculptCopy(const SculptNet& net);
// A falloff curve's value at t (1 at the brush's middle, 0 at its rim): the curve the settings put on every brush, or
// with SculptFalloff::Brush the brush's own, t to the `power` (0: the plateau Flatten and Move use).
double sculptFalloffValue(double t, SculptFalloff f, double power);

// ---------------------------------------------------------------- dabs

// One dab of a brush at `centre` (on the surface); `drag`: how far the brush moved since the last dab (Move, SnakeHook,
// Twist); `mirrored`: a symmetric copy (Twist turns the other way). Adds each touched point's move to `delta` (and its
// mask change to `maskDelta` for the Mask brush): all dabs of one step are worked out from the same state and applied
// together, so the symmetric sides come out exactly mirrored.
struct SculptDab {
    ON_3dPoint centre;
    ON_3dVector drag = ON_3dVector::ZeroVector;
    bool mirrored = false;
    // Card SCULPT-AI-H, the hard-surface brushes. Trim and Planar: the stroke's plane (a point of it and its unit normal;
    // without it the plane of the surface under this dab, Trim's a little lower). Polish: the direction its plane must
    // have (without it the plane that fits the face; with hasPlane: this plane itself, one for the whole stroke). Line: the groove's depth in model units (positive: in; 0: from the
    // strength) and the surface as it was when the stroke began, per point (without it: as it is now, so a second dab
    // at the same place cuts again). sculptSymmetric mirrors the plane with the dab.
    bool hasPlane = false, hasNormal = false;
    ON_3dPoint planeAt = ON_3dPoint::Origin;
    ON_3dVector planeNormal = ON_3dVector::ZAxis;
    double lineDepth = 0;
    const std::vector<ON_3dPoint>* base = nullptr;
    const std::vector<ON_3dVector>* baseN = nullptr;
};
// Card SCULPT-AI-H: sides of a mesh net cut in two at a place of their own (not the middle, as dynamic topology does):
// the side a-b gets a new point the part `t` of the way from a to b, and the faces on it are cut to it (a quad first into
// two triangles). The answer has each cut's new point (-1: a and b are not the two ends of one side, or t is not inside
// 0..1). The net's lists, normals and tree are made again; a mesh's own vertex lists no longer apply afterwards
// (sculptMeshFromNet makes the mesh), as after dynamic topology.
struct SculptEdgeCut {
    int a = 0, b = 0;
    double t = 0.5;
};
std::vector<int> sculptCutEdges(SculptNet& net, const std::vector<SculptEdgeCut>& cuts);
// The plane of the surface under a brush at `centre` (the average place and normal of the points within the radius);
// false when nothing is there.
bool sculptRegionPlane(const SculptNet& net, const ON_3dPoint& centre, double radius, ON_3dPoint& at, ON_3dVector& normal);
// Polish's plane for the face under brushes at `centres`: the face's direction is `given` (when not null) or that of the
// points round the brushes' middles; its points are those within the radius whose normals are within `degrees` of it;
// the plane is the one that fits the calmest of them (least squares; with `given` only its height is fitted). `spread`:
// how far the face's points lie from it, at most. False when no point of such a face is there.
bool sculptPolishPlane(const SculptNet& net, const std::vector<ON_3dPoint>& centres, double radius, double degrees, const ON_3dVector* given,
                       ON_3dPoint& at, ON_3dVector& normal, double* spread = nullptr);
struct SculptStep {
    std::vector<int> points;            // touched
    std::vector<ON_3dVector> delta;     // per touched point
    std::vector<float> maskDelta;       // per touched point (Mask brush)
};
void sculptDab(const SculptNet& net, const SculptSettings& s, SculptBrush brush, bool invert, const SculptDab& dab,
               SculptStep& step, std::vector<int>& slot);
// Applies a step (points moved, masks changed, clamped to 0..1); the points it moved.
std::vector<int> sculptApply(SculptNet& net, const SculptStep& step);
// The dab's copies across the symmetry planes on (including itself first): planes of the world, of `cplane`, or of
// `object` (the object's own frame with its origin at the object's centre; see sculptObjectFrame), as the settings say.
std::vector<SculptDab> sculptSymmetric(const SculptDab& dab, const SculptSettings& s, const ON_Plane& cplane,
                                       const ON_Plane& object = ON_xy_plane);
// An object's own symmetry frame: its frame's axes (Object::frame) through the centre of its bounding box.
ON_Plane sculptObjectFrame(const ON_Geometry& g, const ON_Plane& frame);

// ---------------------------------------------------------------- undo of a stroke

// The points one stroke changed, as they were and are: undo and redo put them on whatever geometry the object has then
// (Document::recordPointsDelta), so the undo step keeps only these points, not a copy of the object.
struct SculptChange {
    SculptNet::Kind kind = SculptNet::Kind::Mesh;
    // Mesh: m_V indices; SubD and brep: net point indices.
    std::vector<int> index;
    std::vector<ON_3dPoint> before, after;
    // A mesh without double-precision vertices: its points as floats here instead (before and after are empty).
    std::vector<ON_3fPoint> before32, after32;
    std::vector<ON_3fVector> normalBefore, normalAfter;  // mesh only
    std::vector<float> maskBefore, maskAfter;           // empty when the mask did not change
    std::unique_ptr<ON_Geometry> apply(const ON_Geometry& g, bool forward) const;
    size_t bytes() const;
};

// ---------------------------------------------------------------- dynamic topology (2026-11-18)
//
// A mesh net's faces changed under the brush: within `radius` of any of `centres`, edges longer than `kSculptSplitAbove`
// x `detail` are cut in two (new points halfway, with the mask, normal and place halfway) and edges shorter than
// `kSculptCollapseBelow` x `detail` are collapsed (not on the mesh's outline, not where it would fold a face over or make
// an edge too long again). Quads there are cut into two triangles first; faces elsewhere stay as they are. Points are
// never renumbered: a collapsed point is left without faces, a dead face is all -1 (it stays in the list), new ones go
// after the others, so a stroke's lists stay valid; sculptMeshFromNet(compact) leaves them out. Only for Kind::Mesh.
// Edges with a fully masked end are left alone. At most `maxSplits` cuts in one call. Afterwards the points whose faces
// changed (inside the radius, not on the outline) are relaxed a little along the surface, so the new faces are not slivers.
constexpr double kSculptSplitAbove = 1.5;
constexpr double kSculptCollapseBelow = 0.5;
struct SculptTopoResult {
    int splits = 0, collapses = 0, triangulated = 0;
    int relaxed = 0;        // points moved along the surface after (towards the middle of their neighbours)
    int firstNewPoint = 0;  // points from here on are new
    // Each new point's two ends (the edge it was put on the middle of), in order from firstNewPoint: what a stroke keeps
    // per point (where the surface was when it began) is carried to the new points by them.
    std::vector<std::array<int, 2>> parents;
    bool changed() const { return splits || collapses || triangulated; }
};
// `moved`: the points this move moved, worked on too wherever they are (a point at the rim can be carried a little out of
// the radius).
SculptTopoResult sculptDynamicTopology(SculptNet& net, const std::vector<ON_3dPoint>& centres, double radius, double detail,
                                       const std::vector<int>* moved = nullptr, int maxSplits = 20000, bool splitOnly = false);
// (splitOnly, card SCULPT-AI-H: long sides are cut and nothing else: no side is merged and no point is evened out, so
// the surface stays exactly where it is. For bringing faces down to a size before a brush works on them.)
// Every quad with a corner among `points` cut into two triangles across its shorter diagonal (a mesh net); how many.
// The net's lists are made again, as after sculptCutEdges.
int sculptTriangulateAt(SculptNet& net, const std::vector<int>& points);
// A mesh net after its faces changed made compact again (at the end of a stroke): points without faces and dead faces
// left out, the rest renumbered in order; its lists, normals and tree made again, one mesh vertex per point. The new
// index of each old point (-1: left out).
std::vector<int> sculptCompact(SculptNet& net);
// A mesh net's edges joined into runs of points, as meshEdgeRuns does for a mesh (Picking.h): every edge, or only the
// open ones (one face), or with `creaseCos` above -1 also those whose faces' normals meet at a cosine below it (or where
// more than two faces meet). Worked out from the net, without the mesh's topology (much quicker on a big mesh).
std::vector<std::vector<int>> sculptEdgeRuns(const SculptNet& net, bool openOnly, double creaseCos = -2);
// The three at once (one pass over the edges): open ones, open and creased (`creaseCos`), all.
struct SculptEdgeRunSets {
    std::vector<std::vector<int>> outline, creases, all;
};
SculptEdgeRunSets sculptEdgeRunSets(const SculptNet& net, double creaseCos);
// The mean length of the net's edges (each face's sides).
double sculptMeanEdgeLength(const SculptNet& net);
// A mesh made from a mesh net after its faces changed: one vertex per point (with `compact`, only points that have faces),
// its faces (triangles and quads), the net's normals and its mask. `doublePrecision`: double vertices as well.
std::unique_ptr<ON_Mesh> sculptMeshFromNet(const SculptNet& net, bool compact, bool doublePrecision);

// Every edge of a mesh net as lines, in pieces by place, kept up to date while a stroke moves points or changes faces:
// only the pieces the stroke reaches are made again, the others stay the same lines (still on the graphics card). For
// meshes too dense to make every line again at each move (2026-12-22).
struct WireSamples;
class SculptLiveEdges {
public:
    using Lines = std::shared_ptr<const std::vector<WireSamples>>;
    // Brought up to `net` after `moved` moved (dynamic topology's face changes are found by themselves); all made the
    // first time. How many pieces were made.
    int update(const SculptNet& net, const std::vector<int>& moved);
    const std::vector<Lines>& pieces() const { return m_lines; }
    void clear() { *this = SculptLiveEdges(); }

private:
    static constexpr int kSide = 8;  // pieces along each side of the box
    ON_BoundingBox m_box;
    std::vector<int> m_pieceOf;              // per point
    std::vector<std::vector<int>> m_points;  // per piece
    std::vector<int> m_ringAt;               // per point: where its neighbours' list was (a changed one is put elsewhere)
    size_t m_ringSize = 0;
    std::vector<Lines> m_lines;
};

// ---------------------------------------------------------------- SculptSubdividePatch, MaskByCavity

// More points within `radius` of any of `centres` (the brush and its symmetric copies, taken together so a face two of
// them reach is refined once): a mesh's edges there longer than `edgeLength` cut in two (the faces beside
// them too, so no cracks: they become triangles); a SubD's faces there subdivided once. The new geometry, and how many
// points it gained; null (with `why`) when there is nothing to do or it is not a mesh or SubD.
std::unique_ptr<ON_Geometry> sculptSubdividePatch(const ON_Geometry& g, const std::vector<ON_3dPoint>& centres, double radius,
                                                  double edgeLength, int& added, std::string& why);
// The mask by cavity: points lying in hollows (below the average of their neighbours, along the normal) get masked,
// the deeper the more; `amount` 0..1 scales it. Returns the mask (sculptMask's layout).
std::vector<float> sculptCavityMask(const ON_Geometry& g, double amount);

}  // namespace dn

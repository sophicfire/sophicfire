// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SDF objects (docs/commands/sdf.md, batch 23): shapes made from signed distance fields, kept as a tree of parts.
//
// An SDF object is a tree: groups hold parts (and other groups) one after another, each part joined to what comes
// before it in its group by its operation (union, subtract, intersect, push, emboss, deboss) with a blend radius that
// rounds the seam. Every part and group has its own place (a transform) and modifiers (round, shell, twist, bend,
// taper, repeats, mirror, noise). The distance at a point is worked out from the tree; the surface where it is zero is
// meshed (marching tetrahedra on a grid, the points then moved onto the surface).
//
// In the document an SDF object is a mesh object (that surface) carrying DNURBS user data (DnSdfData): the tree, how
// finely it is meshed, and the tree's place in the model (the user data's own transform, so a Move, Rotate or Scale of
// the mesh carries the tree along, as voxel objects do). Rhino opens the mesh; DNURBS reads the tree back and meshes it
// again after each change.
//
// The user's WILD design (an SDF tool for architects and sculptors) folded in, rewritten in C++: its parts list with an
// operation and a fillet each, a blend radius per part, groups, and Push/Pull on a box's face that keeps the opposite
// face where it is (sdfPushPull). The distance formulas are our own, written from the public maths of distance
// fields (the round box, capped cylinder, torus and polygon distances, the polynomial smooth minimum).

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct ScalarGrid;  // core/VoxelField.h

enum class SdfShape { Group, Sphere, Box, Cylinder, Capsule, Cone, Torus, Plane, Extrude, Revolve, Field };
enum class SdfOp { Union, Subtract, Intersect, Push, Emboss, Deboss };
enum class SdfModKind { Round, Shell, Twist, Bend, Taper, Repeat, RadialRepeat, Mirror, Noise };
// How a part's seam with what comes before is shaped when it has a blend (修正 2026-11-19): a round fillet, a flat 45°
// chamfer, or steps (the blend radius cut into `steps` stairs). Union, Subtract and Intersect only; the others round.
enum class SdfBlendStyle { Round, Chamfer, Stairs };
const char* sdfBlendStyleName(SdfBlendStyle s);
std::optional<SdfBlendStyle> sdfBlendStyleNamed(const std::string& name);

// English names (what is typed and saved in node files), and back (any case; prefixes are not taken).
const char* sdfShapeName(SdfShape s);
const char* sdfOpName(SdfOp o);
const char* sdfModName(SdfModKind m);
std::optional<SdfShape> sdfShapeNamed(const std::string& name);
std::optional<SdfOp> sdfOpNamed(const std::string& name);
std::optional<SdfModKind> sdfModNamed(const std::string& name);

// A modifier. Domain modifiers bend the space the part is worked out in (Twist, Bend, Taper, Repeat, RadialRepeat,
// Mirror); distance modifiers change the distance (Round, Shell, Noise). On a part the domain ones apply first, in
// their order, then the distance ones.
//   Round         a: radius (grows the shape by it, rounding its edges)
//   Shell         a: wall thickness (a hollow skin centred on the surface)
//   Twist         a: degrees turned per unit along the part's z
//   Bend          a: degrees bent per unit along the part's x (round its y axis)
//   Taper         a: how much the x-y section grows per unit along z (-0.1: 10 % smaller each unit up)
//   Repeat        a: spacing; count copies along `axis` (0 x, 1 y, 2 z) from the part's place on
//   RadialRepeat  count copies round the part's z axis
//   Mirror        axis (0 x, 1 y, 2 z): the part's negative side made a mirror of its positive side
//   Noise         a: height of the bumps; b: their size (wavelength)
struct SdfModifier {
    SdfModKind kind = SdfModKind::Round;
    double a = 0, b = 1;
    int count = 2;
    int axis = 0;
    bool operator==(const SdfModifier&) const = default;
};
bool sdfModIsDomain(SdfModKind m);

// A part or a group. Sizes by shape (in the part's own space, centred on its origin unless said):
//   Sphere    size.x radius
//   Box       size.x, .y, .z the side lengths; rounding the corner radius
//   Cylinder  size.x radius, size.z height (along z); rounding the rim's radius
//   Capsule   size.x radius, size.z whole length (along z, the round ends included)
//   Cone      size.x radius at the bottom, size.y at the top, size.z height (along z; a frustum when size.y > 0)
//   Torus     size.x from the middle to the tube's centre, size.y the tube's radius (round z)
//   Plane     everything below the part's x-y plane (z <= 0); cut with it (Intersect or Subtract)
//   Extrude   loops (closed outlines in the x-y plane, even-odd: an outline inside another is a hole) from z = 0 up
//             size.z; rounding rounds its edges
//   Revolve   loops in (r, z) (r >= 0, the distance from the z axis) turned once round the z axis
//   Field     a sampled distance (SDFFromObjects): `field`, in the part's own space, negative inside
//   Group     its children, joined one after another
struct SdfNode {
    std::string name;
    SdfShape shape = SdfShape::Sphere;
    SdfOp op = SdfOp::Union;
    double blend = 0;   // the smooth radius of the seam with what comes before (0: sharp)
    SdfBlendStyle blendStyle = SdfBlendStyle::Round;
    int steps = 4;      // Stairs: how many
    double depth = 0.5; // Emboss / Deboss: how high or deep; Push: the most it pushes in (0: no limit)
    ON_3dVector size = ON_3dVector(1, 1, 1);
    double rounding = 0;
    std::vector<std::vector<ON_2dPoint>> loops;
    std::shared_ptr<const ScalarGrid> field;
    ON_Xform xform = ON_Xform::IdentityTransformation;  // own space -> the parent's space
    std::vector<SdfModifier> mods;
    std::vector<SdfNode> children;  // Group only
    bool hidden = false;
    ON_Color colour = ON_Color::UnsetColor;  // not used for the surface; kept for the panel and nodes
    // Card 54A (docs/commands/batch54_sdf_region.md): a sampled part's original object (SDFFromObjects: a polysurface,
    // SubD or mesh), in the part's own space, and that object's ID in the model when it was taken (SDFEdit's Refresh
    // takes it again). With it, converting keeps the original geometry outside the blends (sdfExactMesh). Null for parts
    // made otherwise and for parts read from files before version 3.
    std::shared_ptr<const ON_Geometry> source;
    ON_UUID sourceId = ON_nil_uuid;

    bool isGroup() const { return shape == SdfShape::Group; }
};

// The whole tree and how finely it is meshed.
struct SdfTree {
    SdfNode root;           // a Group
    int resolution = 128;   // grid cells along the longest side of the shape's box, when idle (修正 2026-11-19: was 64)
    int coarse = 64;        // while dragging (was 32)
    SdfTree() { root.shape = SdfShape::Group, root.name = "SDF"; }
};

// A part's place in the tree: child indices from the root ({} is the root).
using SdfPath = std::vector<int>;
std::string sdfPathText(const SdfPath& p);          // "2/0" ("" for the root)
std::optional<SdfPath> sdfPathRead(const std::string& text);
SdfNode* sdfAt(SdfTree& t, const SdfPath& p);
const SdfNode* sdfAt(const SdfTree& t, const SdfPath& p);
// Every node's path, in tree order (the root first), with its depth.
std::vector<std::pair<SdfPath, int>> sdfPaths(const SdfTree& t);
// The transform from a node's own space to the tree's space (its parents' and its own).
ON_Xform sdfToTree(const SdfTree& t, const SdfPath& p);

// A new part of a shape with sizes in proportion to `scale` (a sphere of radius scale ...), named "Sphere 2" and so on
// after the others in `t`.
SdfNode sdfDefaultPart(SdfShape s, double scale, const SdfTree* t = nullptr);

// ---- distances

// The signed distance at `p` (the tree's space): negative inside. Hidden parts are left out.
double sdfDistance(const SdfTree& t, const ON_3dPoint& p);
// The distances of many points at once: the same numbers as sdfDistance point by point, worked out in each small
// block of the points' box from the parts that reach it only (roadmap 15, item 2). `partsPerBlock`: how many parts a
// block worked out on average (the number of parts when the tree is one every part is worked out for everywhere).
std::vector<double> sdfDistances(const SdfTree& t, const std::vector<ON_3dPoint>& points, double* partsPerBlock = nullptr);
double sdfDistance(const SdfNode& n, const ON_3dPoint& p);  // p in the node's parent's space
// The 2D signed distance to closed outlines (even-odd), negative inside.
double sdfLoops2D(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p);
// The polynomial smooth minimum and maximum with radius k (the plain min / max when k <= 0).
double sdfSmin(double a, double b, double k);
double sdfSmax(double a, double b, double k);
// The chamfered and stepped minimum and maximum (a 45° flat, or `steps` stairs, across radius k), from the public
// maths of such seams (as in the hg_sdf library's descriptions, MIT), written here on our own.
double sdfChamferMin(double a, double b, double k);
double sdfChamferMax(double a, double b, double k);
double sdfStairsMin(double a, double b, double k, int steps);
double sdfStairsMax(double a, double b, double k, int steps);
// Smooth 3D noise in about -1..1 (our own gradient noise on a hashed lattice).
double sdfNoise(const ON_3dPoint& p);

// The box the shape lies in (the tree's space), grown a little for blends; unset when there is nothing (or only
// endless shapes, such as a plane alone).
ON_BoundingBox sdfBounds(const SdfTree& t);

// ---- meshing

struct SdfMeshSettings {
    int resolution = 64;     // cells along the box's longest side
    bool project = true;     // the points moved onto the surface (two Newton steps along the gradient)
    bool dual = true;        // dual contouring (straight sharp edges, fewer faces); false: tetrahedra (the old way)
    bool sharpen = true;     // dual: points moved onto the sharp edges and corners (card 77L: SdfSharpen.h)
    int threads = 0;         // 0: as many as the machine has
};
// The closed mesh of the surface (the tree's space), with normals. Empty when there is nothing.
ON_Mesh sdfMesh(const SdfTree& t, const SdfMeshSettings& s = {}, const std::function<bool(double)>& progress = {});
// Roadmap 15, item 2: meshing works out, in each small block of space, only the parts that can change the value there
// (the same values and the same mesh as with every part everywhere; on by default, DNURBS_SDF_NEARPARTS=0 starts with
// it off). For measuring and for the tests that compare the two.
void sdfSetNearParts(bool on);

// ---- the object

// The object's mesh: the tree's surface put in the model by `toWorld`, carrying the tree (DnSdfData). `coarse`: meshed
// with the tree's coarse resolution (while dragging). Empty (no faces) when the tree has no surface.
ON_Mesh sdfObjectMesh(const SdfTree& t, const ON_Xform& toWorld, bool coarse = false);
// A tree carried without a surface (no points, no faces): what SDF nodes pass along before SDF To Mesh.
ON_Mesh sdfCarrier(const SdfTree& t, const ON_Xform& toWorld = ON_Xform::IdentityTransformation);

struct SdfObject {
    SdfTree tree;
    ON_Xform toWorld = ON_Xform::IdentityTransformation;
};
// The tree a geometry carries; nothing when it is not an SDF object (no user data, or a mesh edited as a mesh since).
std::optional<SdfObject> sdfOf(const ON_Geometry& geometry);
bool isSdf(const ON_Geometry& geometry);

// The tree written out and read back (the same bytes as in the 3dm file; for tests and node files).
std::string sdfWrite(const SdfTree& t);
std::optional<SdfTree> sdfRead(const std::string& bytes);

// ---- picking

struct SdfHit {
    ON_3dPoint point;      // on the surface, the tree's space
    SdfPath part;          // the visible primitive nearest the surface there (its own distance closest to 0)
    int face = -1;         // what Push/Pull moves there: 0 +x, 1 -x, 2 +y, 3 -y, 4 +z, 5 -z (a box's faces; the top and
                           // bottom of a cylinder, capsule, cone or extrusion), 6 the round side (a sphere, the side of a
                           // cylinder, capsule or cone, a torus' tube); -1 nothing (a plane, a revolve, a sampled field)
    ON_3dVector normal = ON_3dVector::ZeroVector;  // the way that face moves out, in the part's own space (unit)
};
// The first point of the surface along the ray (the tree's space), by sphere tracing; nothing when it misses.
std::optional<SdfHit> sdfRayHit(const SdfTree& t, const ON_Line& ray);
// Card SDF-PP (docs/commands/sdf.md): the part, face and normal at each of these points on the surface (the tree's space),
// as sdfRayHit gives them where its ray meets the surface; the parts are worked out once for all the points.
std::vector<SdfHit> sdfHitsAt(const SdfTree& t, const std::vector<ON_3dPoint>& points);
// Whether each point on the surface (the tree's space) is seen from the side `towards` points to (nothing of the shape
// in the way, from just off the surface to the shape's box).
std::vector<char> sdfSeenFrom(const SdfTree& t, const std::vector<ON_3dPoint>& points, const ON_3dVector& towards);

// ---- edits

// WILD's Push/Pull: the box part's face `face` moved out by `distance` (in by a negative one) along its normal, the
// opposite face staying where it is (no side shorter than `minSide`). False when the part is not a box.
bool sdfPushPull(SdfTree& t, const SdfPath& part, int face, double distance, double minSide = 1e-3);
// The same for any part's face as sdfRayHit gives it (`normal` from the hit: which side of a round part). A box, a
// cylinder, capsule, cone or extrusion's top or bottom: that end moves, the other stays. A sphere, or the round side of
// a cylinder, capsule or cone: that side moves, the opposite side stays (the radius grows by half and the centre goes
// half). A torus: its tube gets thicker by `distance`. False when the part has no such face.
bool sdfPushPull(SdfTree& t, const SdfPath& part, int face, const ON_3dVector& normal, double distance,
                 double minSide = 1e-3);
// A part removed / duplicated (the copy right after it) / moved up or down among its siblings / put in a group of its
// own. The path of what is selected afterwards; nothing when it cannot be done (the root, or the last part).
std::optional<SdfPath> sdfRemove(SdfTree& t, const SdfPath& p);
std::optional<SdfPath> sdfDuplicate(SdfTree& t, const SdfPath& p);
std::optional<SdfPath> sdfMove(SdfTree& t, const SdfPath& p, int by);
std::optional<SdfPath> sdfGroup(SdfTree& t, const SdfPath& p);
// A part added after `after` in its group (or at the end of the group `after` is, when it is a group). Its path.
SdfPath sdfInsert(SdfTree& t, const SdfPath& after, SdfNode part);
// The number of visible primitives (not groups).
int sdfPartCount(const SdfTree& t);

// ---- from objects

// A sampled distance field from closed meshes (in the model): `cells` grid cells along the longest side. The grid
// is in the meshes' own coordinates (the part's place stays the identity). Null with `why` when there is nothing.
// Card 54C: open sheets (a leaf, a card, cloth) as a shell `thickness` thick: the distance to the triangles less half of
// it (no inside needed).
std::shared_ptr<const ScalarGrid> sdfShellFieldFromMeshes(const std::vector<const ON_Mesh*>& meshes, int cells, double thickness,
                                                          std::string* why = nullptr);
std::shared_ptr<const ScalarGrid> sdfFieldFromMeshes(const std::vector<const ON_Mesh*>& meshes, int cells,
                                                     std::string* why = nullptr,
                                                     const std::function<bool(double)>& progress = {});

// ---- card SDF-DISP: sampled parts grown as far as the blends reach

// How far past the parts the tree's seams can move the surface (1.25 times the largest Blend: a round seam's surface
// lies where the smaller distance is at most a quarter of it and the larger at most that more).
double sdfBlendReach(const SdfTree& t);
// The room a sampled part's grid needs past its source (its own space; `scale` its place's scale in the tree).
double sdfFieldNeededRoom(const SdfNode& n, double reach, double scale);
struct SdfFieldFit {
    int grown = 0;                   // sampled parts sampled again with more room
    size_t nodesBefore = 0, nodesAfter = 0;
    double seconds = 0;
    bool short_ = false;             // some grid is short and was not grown (resample false)
    std::vector<std::string> notes;  // what could not be done, in words (a part with no original object ...)
};
// Each sampled part whose grid does not reach as far as the blends: sampled again from its original object with the
// room they need (the same step; exact distances out to there), so a blend of any size is smooth. Parts without an
// original object are named in `notes`. `resample` false: only checked.
SdfFieldFit sdfFitFieldsToBlends(SdfTree& t, bool resample = true);

// ---- card 54A: the tree made ready to work out many times, with each point's "owner"

// What decides the distance at a point: the visible primitive whose own distance it is exactly (`leaf`, an index into
// SdfField::leaves()), or `band`: a blend (|a - b| < Blend: the smooth seam's band), a push / emboss / deboss changing
// it there, or a part whose own shape is not kept exactly (Twist, Bend, Taper, Shell, Noise; rounded boxes) deciding it.
// Outside every band the distance is exactly the owner's (the polynomial smooth minimum is exactly min(a, b) where
// |a - b| >= k).
struct SdfTag {
    double d = 0;
    int leaf = -1;
    bool band = false;
};

// A visible primitive of the tree, in tree order.
struct SdfLeaf {
    SdfPath path;
    const SdfNode* node = nullptr;  // in the tree the field was made from
    bool exact = true;              // its own surface can be kept as it is (a primitive, or a sampled part with its source)
    std::string why;                // why not, in words ("Twist on Group 1", "only the sampled grid, no original object")
    // Its own space -> the tree's, one per copy (Repeat, RadialRepeat and Mirror on it or a group round it make copies).
    std::vector<ON_Xform> copies;
    bool negated = false;           // taken away (Subtract): its surface faces inwards in the result
};

class SdfField {
public:
    explicit SdfField(const SdfTree& t);  // `t` must outlive the field
    ~SdfField();
    SdfField(const SdfField&) = delete;
    SdfField& operator=(const SdfField&) = delete;
    const SdfTree& tree() const;
    const std::vector<SdfLeaf>& leaves() const;
    // A leaf's own distance worked out another way (in its own space): a sampled part's exact distance to its source.
    void setLeafDistance(int leaf, std::function<double(const ON_3dPoint&)> distance);
    double distance(const ON_3dPoint& p) const;  // the tree's space, as sdfDistance (with the leaf distances set)
    SdfTag tagged(const ON_3dPoint& p) const;
    ON_3dVector gradient(const ON_3dPoint& p, double e) const;
    // A leaf's own distance at a point of the tree's space, through copy `copy`'s place (its modifiers' distance part).
    double leafDistance(int leaf, int copy, const ON_3dPoint& p) const;
    // Card 54B (SdfRegion): a region weight w (0 .. 1) over the tree's space. With it the distance is
    // d_S + w (d - d_S), d_S leaf 0's own distance (its first copy: the base object) and d the tree's: where w is 0 the
    // base alone decides (leaf 0, not a band), where it is 1 the tree, between a band. Empty: no region.
    void setRegion(std::function<double(const ON_3dPoint&)> w);

private:
    void prepareCulling();
    struct Impl;
    std::unique_ptr<Impl> m;
};

// The surface of the field inside `box` (the tree's space), dual contoured on a grid `h` apart. Unlike sdfMesh the box's
// sides do not close it: the surface is cut open where it leaves the box. Normals from the field. `where`, when given:
// only grid points it takes are worked out (the cubes round the others are left out).
// Card 54A: the copies a node's Repeat / RadialRepeat / Mirror make of what is inside it (its own space, before its
// transform); one identity when it has none.
std::vector<ON_Xform> sdfFoldCopies(const SdfNode& n);

ON_Mesh sdfMeshInBox(const SdfField& f, const ON_BoundingBox& box, double h, int threads = 0,
                     const std::function<bool(const ON_3dPoint&)>& where = {});

// ---- SDFEdit's state, for the SDF panel: the object being edited, the part chosen, the tree as it is now.
struct SdfEditState {
    bool active = false;
    std::uint64_t object = 0;
    SdfTree tree;
    SdfPath selected;
    ON_Xform toWorld = ON_Xform::IdentityTransformation;
    // The chosen part's frame in the model (where the gumball sits), unset when nothing is chosen.
    std::optional<ON_Plane> frame;
    unsigned version = 0;  // goes up at every change
};
const SdfEditState& sdfEditState();
SdfEditState& sdfEditStateMutable();

}  // namespace dn

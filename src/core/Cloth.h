// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 63B (docs/commands/batch63_pattern_cloth.md, "63B 布料求解"): the cloth solve of the pattern pieces and seams of
// card 63A (core/Pattern.h), on the one physics solver of batch 23 / card 72D (core/nodes/Physics.h, PhysicsGoals.h).
// No Qt here: the ClothSim command, the cloth.* nodes and MCP's cloth op=sim all use this.
//
// - Meshing, the Balloon way (Inflate's): each piece's outline sampled by arc length, a triangular lattice inside,
//   Delaunay with the outline's edges kept. The outline's points are chosen per segment so that the two sides of every
//   seam get the same number of points at the same fractions of their lengths (a one-to-many seam's chain junctions are
//   points on both sides): each seam pair is two mesh vertices. "Grid density" (WEINKLE's meshDensity, 10-42) sets the
//   cell size: about that many cells across the largest cloth piece.
// - Goals, each a projection the solver averages per particle (the cloth's own ones bundled one per piece, one weight per
//   point so every point of the cloth weighs the same):
//   stretch (every mesh edge, rest = its flat length x the piece's shrink, which eases to a new value; a squashed edge
//   counts for little, so cloth wrinkles: kind "Stretch"),
//   bending (on every inner edge the two triangles' tips kept at their flat distance: kind "Hinge"),
//   seams (each arc-length pair pulled together, ramped in over the first iterations as WEINKLE does: kind "Seam"),
//   friction on the bodies (a point touching one held where it touched until pulled a little way: kind "Friction"),
//   and the 72D goals as they are: load (a piece's up or down force), anchors (pins; a rigid piece without pins is held
//   where it is placed, WEINKLE's frame), rigid (a rigid piece with pins moves and turns as one), floor, collisions with
//   bodies (collideBody: spheres, boxes and cylinders by their formulas, other solids by the distance to their mesh or
//   SDF) and pressure (inflation, as Balloon's Inflate).
// - The solve: Solver::solve with a RunLimit (steps, seconds, a stop flag), Solver::grab to drag, Solver::addGoal to pin
//   while it runs, Solver::residuals and energy for the status line.
//
// Card 68A (docs/commands/batch68_garments.md): cloth against cloth and against itself (a spatial hash of every cloth
// particle, kept a thickness apart, the particles near each other on the cloth or across a seam left out: kind
// "SelfCollide"), fabric presets (core/Fabric.h: each edge's stretch stiffness by its direction against the piece's grain
// line, the bending by the bending length, the force by the weight, the friction), friction on the floor too, pins that
// hold a small patch (not one particle: less stretch beside a pin), and bodies made of several closed parts (a mannequin's
// torso and limbs: inside any part is inside).
//
// Clean room: the parameters and their ranges follow the user's own DONG WEINKLE v15 (meshDensity, seamStrength,
// stiffness, damping, a piece's restScale and forceY); Marvelous Designer only as public tutorials describe it.

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "core/ObjectInfo.h"
#include "core/Pattern.h"
#include "core/nodes/PhysicsGoals.h"

namespace dn {

// ---- meshing -----------------------------------------------------------------------------------------------------------

// One piece meshed: its points flat (`flat`, world, on the piece's own 2D curve) and placed in 3D (`placed`, the start
// of the solve), triangles (counter-clockwise seen from the piece frame's z), edges with their flat lengths, and per
// segment its points in order along it (both ends included: a segment's end is the next one's start).
struct ClothPieceMesh {
    ObjectId object = 0;
    ON_UUID uuid = ON_nil_uuid;
    std::string name;
    bool rigid = false;
    double shrink = 1, force = 0;
    ON_Color color;
    std::string fabric;  // card 68A: the piece's fabric preset (empty: none)
    double grain = 0;    // card 68A: the grain line's angle in the piece's plane (radians from plane.xaxis)
    ON_Plane plane;  // the plane of the piece's 2D curve (card 63C: the result keeps its points' flat places in it)
    std::vector<ON_3dPoint> flat, placed;
    std::vector<std::array<int, 3>> triangles;
    std::vector<std::pair<int, int>> edges;
    std::vector<double> edgeLength;  // flat
    std::vector<int> outline;         // the outline's points, in order round it
    struct Segment {
        int id = 0;
        std::vector<int> points;
    };
    std::vector<Segment> segments;
    const Segment* segment(int id) const;
    // As a mesh at `points` (the placed points, or the solved ones), with normals.
    ON_Mesh mesh(const std::vector<ON_3dPoint>& points) const;
};

// A seam's point pairs (piece index and point index on each side), from the meshes.
struct ClothSeamPairs {
    std::string name;
    double strength = 1;
    bool matched = true;  // every pair vertex to vertex, the two sides' counts equal (false: some taken as the nearest)
    std::vector<std::array<int, 4>> pairs;  // (piece A, point A, piece B, point B)
};

struct ClothMeshing {
    double cell = 0;  // the lattice spacing used
    std::vector<ClothPieceMesh> pieces;
    std::vector<ClothSeamPairs> seams;
    std::vector<std::string> problems;  // what could not be meshed or sewn (said)
};
// The cell size the density gives (WEINKLE's rule, on the largest cloth piece): about `density` cells across it.
double clothCellSize(const Document& doc, double density);
// Every pattern piece meshed (cell 0: from the document's meshDensity) and the seams paired.
ClothMeshing meshPattern(const Document& doc, double cell = 0);
// One closed planar outline meshed the same way (the cloth.mesh node; no seams): its points in the plane, triangles.
bool meshOutline(const std::vector<ON_3dPoint>& outline, const ON_Plane& plane, double cell, std::vector<ON_3dPoint>& points,
                 std::vector<std::array<int, 3>>& triangles, std::string* why = nullptr);

// ---- bodies the cloth collides with ---------------------------------------------------------------------------------------

// A document object as a body: a sphere, box or cylinder (a one-face sphere, a six-face box, a capped cylinder) by its
// formula; an SDF object by its distance field; any other mesh, SubD, surface or polysurface by the distance to its mesh
// (a grid of its triangles: only near the surface, `band` wide; inside by the nearest faces' normals). Null when it has
// no solid shape (a curve, a point, text ...).
// `kind` gets what it was taken as: "sphere", "box", "cylinder", "sdf" or "mesh" (the fast paths are the first three).
nodes::physics::BodyPtr clothBodyOf(const std::shared_ptr<const ON_Geometry>& g, double tol, double band, std::string* kind = nullptr);
// A closed or open triangle mesh as a body with a grid of its triangles (fast for many triangles). Card 68A: a mesh of
// several separate parts is their union (inside any is inside: a mannequin's torso and limbs that overlap); a closed part
// tells a point inside it from one outside however far from its surface (beyond the band too, by counting crossings).
nodes::physics::BodyPtr clothMeshBody(const ON_Mesh& m, double band);
// Card 68A: the half-space below a plane (the floor, for its friction).
nodes::physics::BodyPtr clothFloorBody(const ON_Plane& plane);
// WEINKLE's supports (DNURBS.Cloth) as bodies (their sizes are full widths; a cylinder stands along the support's up).
std::vector<nodes::physics::BodyPtr> clothSupportBodies(const ClothParams& p);

// ---- the cloth's goals ------------------------------------------------------------------------------------------------------

// The rest-length scale a piece's stretch goal reads; ClothSim eases it to `target` (a shrink changed mid-run).
struct ClothScale {
    std::atomic<double> now{1};
    double target = 1;
};
// Where the points touching a body were when ClothSim last looked (its friction goals pull them back along the surface).
struct ClothFriction {
    std::vector<ON_3dPoint> anchor;
    std::vector<char> touching;
    nodes::physics::BodyPtr body;
    double margin = 0;
    ON_BoundingBox reach;
};
namespace cloth {
// The stiffness (WEINKLE's 0.2-1) as the strengths of the stretch and bending goals.
double stretchStrength(double stiffness);
double bendStrength(double stiffness);
// A piece's force (WEINKLE's forceY, -800..800, up +) as a load's move per iteration for a cell size.
ON_3dVector loadOf(double force, double cell);
// Every edge of a mesh kept at its rest length x scale (one goal, kind "Stretch"). Card 68A: `stiffness` (one per edge,
// 0..1; empty: all 1) weighs each edge in its points' average: a fabric's warp, weft and bias.
nodes::physics::GoalPtr stretch(const std::vector<ON_3dPoint>& points, const std::vector<std::pair<int, int>>& edges,
                                const std::vector<double>& rest, std::shared_ptr<const ClothScale> scale, double strength,
                                const std::vector<double>& stiffness = {});
// Bending on every inner edge of the triangles, flat at rest (one goal, kind "Hinge"): the two tips of the edge's triangles
// kept at their flat distance x the scale.
nodes::physics::GoalPtr bend(const std::vector<ON_3dPoint>& points, const std::vector<std::array<int, 3>>& triangles, double strength,
                             std::shared_ptr<const ClothScale> scale = {});
// Card 68A: bending linear in the fold (kind "Hinge"): each inner edge's four points (`flat`: where they lie flat) held
// to sum K_i x_i = 0 with the flat triangles' cotangent weights K; a fabric's bending.
nodes::physics::GoalPtr bendLinear(const std::vector<ON_3dPoint>& points, const std::vector<ON_3dPoint>& flat,
                                   const std::vector<std::array<int, 3>>& triangles, double strength);
// Point pairs pulled together, ramped in over `ramp` iterations (one goal, kind "Seam").
nodes::physics::GoalPtr seam(const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& pairs, double strength, int ramp);
// Card 68A: cloth kept `thickness` off itself and other cloth (one hard goal, kind "SelfCollide"): every pair of points
// nearer than that is pushed apart, found with a spatial hash each iteration; `links` are the cloth's edges and `joined`
// its seam pairs (indices into `points`): points within two links of each other (a seam pair's two points as one) are left
// out, as they lie that near anyway.
nodes::physics::GoalPtr selfCollide(const std::vector<ON_3dPoint>& points, const std::vector<std::pair<int, int>>& links,
                                    const std::vector<std::pair<int, int>>& joined, double thickness);
// The fabric's stiffness of each edge (by its flat direction against the grain angle in `plane`); empty without a fabric.
std::vector<double> edgeStiffness(const ClothPieceMesh& pm);
}  // namespace cloth

// ---- the simulation ----------------------------------------------------------------------------------------------------------

struct ClothRunOptions {
    ClothParams params;          // meshDensity, seamStrength, stiffness, damping, supports
    bool floor = true;
    double floorZ = 0;
    double pressure = 0;         // inflation (Balloon): 0 none, 1 about Inflate's Pressure=1
    bool collideAll = true;      // every shown solid in the model (not the pieces or cloth results), else `obstacles`
    std::vector<ObjectId> obstacles;
    double gap = -1;             // how far the cloth keeps off bodies (< 0: a quarter of the cell)
    // Card 68A: cloth against cloth and itself (kind "SelfCollide"), `thickness` apart (<= 0: the largest fabric thickness,
    // at least 0.8 of the cell).
    bool selfCollide = true;
    double thickness = -1;
    // Card 68A: a pin holds the particle nearest it and, more softly, its neighbours on the cloth.
    bool pinPatch = true;
    // Card 63C: start each piece where its last kept result lies (its points found by their flat places, scaled to the
    // piece's box: a piece made wider starts from the old drape made wider) instead of at its placement.
    bool fromLast = false;
};

struct ClothStatus {
    int particles = 0, triangles = 0, pieces = 0, seams = 0, bodies = 0;
    long long iterations = 0;
    double energy = 0;
    double maxStretch = 0;   // the largest edge stretch, a fraction (0.03: 3% longer than its rest)
    double meanStretch = 0;
    bool atRest = false;
    bool diverged = false;
    double frameMs = 0;      // the last frame's time
    int frameIterations = 0;
    struct SeamGap {
        std::string name;
        double gap = 0;      // the widest pair apart now
        bool open = false;   // wider than the tolerance (a tenth of the cell)
        ON_3dPoint where;    // the middle of that widest pair
    };
    std::vector<SeamGap> seamGaps;
    std::vector<std::string> bodyKinds;
    // Card 68A: cloth points nearer each other than the thickness (not neighbours): 0 when no fold passes through.
    int selfContacts = 0;
    double thickness = 0;  // the self-collision thickness used (0: off)
    std::string line() const;  // "1234 particles, energy 0.12, max stretch 2.1%, at rest"
};

class ClothSim {
public:
    // The document's pattern meshed and the goals made, the particles where the pieces are placed. False with `why`.
    bool setup(const Document& doc, const ClothRunOptions& o, std::string* why = nullptr);
    bool ready() const { return !m_mesh.pieces.empty(); }
    // Runs until at rest or a limit (Solver::solve), easing changed shrinks as it goes.
    nodes::physics::RunReport run(const nodes::physics::RunLimit& limit);
    // One frame of the live preview: iterations for about `seconds` (at least one).
    nodes::physics::RunReport frame(double seconds);
    void reset();  // back to the placements
    // Stiffness, seam strength, damping changed: the goals made again, the particles where they are. A new density meshes
    // again (and starts again).
    void setParams(const ClothParams& p);
    // The floor, pressure or gap changed too: the same (the bodies stay as they were found).
    void setOptions(const ClothRunOptions& o);
    const ClothRunOptions& options() const { return m_o; }
    // A piece's shrink changed: its rest lengths ease there.
    void setShrink(const ON_UUID& piece, double shrink);
    // Dragging: the nearest particle to the ray (within `radius`), grabbed at its place; moved; let go.
    int grab(const ON_Line& ray, double radius);
    void drag(const ON_Line& ray);
    void dragTo(const ON_3dPoint& target);
    void release();
    bool dragging() const { return m_grab >= 0; }
    // A pin added while it runs on the particle nearest the ray (or the point): held where it is now. Its piece and place
    // in `piece` / `at` (to keep it on the piece when the run is accepted). False when no particle is near.
    bool pin(const ON_Line& ray, double radius, ON_UUID* piece = nullptr, ON_3dPoint* at = nullptr);
    bool pinNear(const ON_3dPoint& p, ON_UUID* piece = nullptr, ON_3dPoint* at = nullptr);
    ClothStatus status() const;
    const ClothMeshing& meshing() const { return m_mesh; }
    const nodes::physics::Solver& solver() const { return m_solver; }
    // Each piece's points now (its particles' places).
    std::vector<ON_3dPoint> piecePoints(size_t piece) const;
    // Each piece as a mesh where it is now.
    std::vector<ON_Mesh> meshes() const;
    // The particle a piece's point is.
    int particleOf(size_t piece, int point) const { return m_particle[piece][size_t(point)]; }

private:
    void makeGoals(const nodes::physics::Solver* previous);
    void ease();
    void holdFriction();
    const Document* m_doc = nullptr;
    ClothRunOptions m_o;
    ClothMeshing m_mesh;
    std::vector<std::shared_ptr<ClothScale>> m_scale;  // per piece
    std::vector<nodes::physics::BodyPtr> m_bodies;
    std::vector<std::string> m_bodyKinds;
    nodes::physics::Solver m_solver;
    std::vector<std::vector<int>> m_particle;  // per piece, per point
    std::vector<std::pair<size_t, int>> m_owner;  // per particle: piece, point
    std::vector<std::pair<size_t, std::shared_ptr<ClothFriction>>> m_friction;  // the friction goals and their anchors
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> m_runPins;  // pins added while it runs: the particle's start, where held
    int m_grab = -1;
    size_t m_selfGoal = size_t(-1);  // card 68A: the self-collision goal (none: -1)
    double m_thickness = 0;
    ON_Plane m_dragPlane;
    double m_frameMs = 0;
    int m_frameIterations = 0;
};

// ---- the result in the document ------------------------------------------------------------------------------------------------

constexpr const char* kClothLayer = "布料";
constexpr const char* kClothOfKey = "DNURBS.ClothOf";  // a result mesh's user text: its piece's id
// The cloth result of a piece (its mesh object), else null.
const Object* clothResultOf(const Document& doc, const ON_UUID& piece);
bool isClothResult(const Object& o);
// The sim's meshes into the document (inside the open undo step): each piece's result mesh made or replaced, on the 布料
// layer in the piece's colour; the run's parameters kept (DNURBS.Cloth) and its new pins on their pieces. The objects.
// Card 63C: each mesh keeps its points' flat places (in the piece's plane) as texture coordinates (what the stretch map,
// ClothBake and PatternsOut read, and where a later run with fromLast starts); a stretch map shown stays shown.
std::vector<ObjectId> applyClothResult(Document& doc, const ClothSim& sim, const std::vector<std::pair<ON_UUID, ON_3dPoint>>& newPins = {});

// ---- MCP's cloth op=sim and op=status -------------------------------------------------------------------------------------

struct ClothSimRun {
    bool ok = false;
    std::string why;
    nodes::physics::RunReport report;
    ClothStatus status;
    std::vector<nodes::physics::Residual> residuals;
    std::vector<ObjectId> made;  // the result meshes (when kept)
    double seconds = 0;
    bool fromLast = false;  // card 63D: started from the kept results
};
// The pattern solved headless: to rest (steps 0; at most 200000 iterations) or `steps` iterations, within `seconds`; the
// result kept in the document (inside the open undo step) when `keep`.
ClothSimRun runCloth(Document& doc, const ClothRunOptions& o, long long steps, double seconds, bool keep);
// What op=sim answers: how it stopped, particles, energy, stretch, each seam's gap (and where the open ones are), the
// result's objects, the residuals by kind.
Info clothRunInfo(const ClothSimRun& r);
// op=status (without a running ClothSim): each piece's result mesh (or none), the parameters.
Info clothResultsInfo(const Document& doc);

}  // namespace dn

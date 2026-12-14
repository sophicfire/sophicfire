// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Goal-based form finding (docs/commands/physics_nodes.md; batch 23 card B). No Qt here.
//
// A goal holds a few points and says where it wants each of them: every iteration it gives, for each of its points, a
// move (from where the point is now to where the goal would put it) and a weight. Points of different goals that start
// at the same place are one particle. The solver adds up, for each particle, the weighted moves of every goal that holds
// it and moves the particle by their weighted average (the projection-and-average scheme described in public papers on
// projective dynamics and shape-up style solvers), optionally carrying some of the last step's velocity along
// (momentum). Hard goals are applied after that, directly, so they always hold.
//
// Goals travel along node links as geometry (GoalObject): they are not drawn and never baked (their ObjectType is
// unknown); the Show node turns them into lines and points.

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::nodes::physics {

class Goal {
public:
    virtual ~Goal() = default;
    // "Anchor", "Length" ... (English; the kind's name).
    std::string kind;
    // Where its points are when the goal is made: which particle each is (the solver merges points that start together).
    std::vector<ON_3dPoint> start;
    double strength = 1;
    // Applied after the averaged step, directly (Anchor, On Plane ... when asked).
    bool hard = false;
    // The shape the goal was made from (a mesh, a polyline, a line); the solver gives it back with its points moved.
    std::shared_ptr<const ON_Geometry> source;
    // For each point i: where the goal wants it moved now (`move[i]`) and how much that counts (`weight[i]`; 0 when the
    // goal does not act on it now, as a floor a point is above). `p` are the points' places now, in `start`'s order.
    virtual void project(const ON_3dPoint* p, ON_3dVector* move, double* weight) const = 0;
    // What the Show node draws of it at points `p`: lines between its points, by default none, and points.
    virtual void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>& points) const;
    // Card 72D: how far the goal is from being met at `p`, in its own measure (a length goal: how far off its length; a
    // flat-quad goal: its corners' largest distance from their plane; an angle goal: radians). By default the largest
    // move it asks of one of its points now.
    virtual double residual(const ON_3dPoint* p) const;
    // Card 72D: a push that is never "met" (a load, a pressure, wind): left out of the energy and the residuals.
    bool force = false;
    // Card 72D (and batch 63's seams): iterations over which its weight rises from nothing to `strength` (0: at once), so
    // a strong goal that starts far from met (a seam pulling two panels together) does not fling the points.
    int ramp = 0;
    // Card 77J: a goal that only acts outside an allowed range (a length clamp, an angle clamp, a constraint with lower <
    // upper). While it acts on a point that point carries no momentum, so it lands on the bound instead of being carried
    // past it into the allowed range.
    virtual bool inequality() const { return false; }
    // Card 77J: a goal whose move is shared out among its points along a gradient (a length, a constraint projection), so
    // each point takes part of the correction. Gauss-Seidel moves one point at a time, so it counts how much of the
    // correction that point's own step makes (its squared move over the sum of the squared moves).
    virtual bool splitsMove() const { return false; }
};

using GoalPtr = std::shared_ptr<const Goal>;

// A goal as a node value (a geometry nobody draws or bakes).
class GoalObject : public ON_Geometry {
    ON_OBJECT_DECLARE(GoalObject);

public:
    GoalObject() = default;
    explicit GoalObject(GoalPtr g) : goal(std::move(g)) {}
    GoalPtr goal;
    int Dimension() const override { return 3; }
    bool GetBBox(double* boxmin, double* boxmax, bool grow = false) const override;
    bool Transform(const ON_Xform&) override { return false; }
    bool IsValid(ON_TextLog* = nullptr) const override { return goal != nullptr; }
};

// The goal a value holds, else null.
GoalPtr goalOf(const ON_Geometry* g);

// ---- the goals (Physics.cpp). Strength is each goal's weight; a weight of 0 or less is taken as 0.
GoalPtr anchor(const ON_3dPoint& p, const ON_3dPoint& target, double strength, bool hard);
GoalPtr anchorXYZ(const ON_3dPoint& p, bool x, bool y, bool z, double strength, bool hard);
GoalPtr load(const std::vector<ON_3dPoint>& pts, const ON_3dVector& force, double strength);
GoalPtr floorGoal(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane, double strength, bool hard);
// Rest length < 0: the line's own length (card N-C: 0 is a real 0, pulling the ends together). With lower < upper (both
// >= 0), a clamp: it acts only outside [lower, upper].
GoalPtr length(const ON_Line& line, double rest, double lower, double upper, double strength,
               std::shared_ptr<const ON_Geometry> source = {});
GoalPtr equalLength(const std::vector<ON_Line>& lines, double strength);
// Rest angle in radians; < 0: the angle the lines make now.
GoalPtr angle(const ON_Line& a, const ON_Line& b, double rest, double strength);
// Goals made from a mesh, one per face or per vertex: "Planarize" (each quad flat), "Pressure" (each face pushed along
// its normal by `value` times its area), "Smooth" (each inner vertex to the middle of its neighbours) and "Soap Film"
// (each inner vertex to the cotangent-weighted middle of its ring: a minimal surface).
std::vector<GoalPtr> meshGoals(const std::string& what, std::shared_ptr<const ON_Mesh> mesh, double value, double strength);
// Card N-C (docs/commands/node_editor_gh.md): wind on a mesh, one goal per face: each face pushed along its normal by the
// part of `wind` across it, times its area (a face edge-on to the wind feels none).
std::vector<GoalPtr> windGoals(std::shared_ptr<const ON_Mesh> mesh, const ON_3dVector& wind, double strength);
// Volume <= 0: the volume the mesh has now.
GoalPtr volume(std::shared_ptr<const ON_Mesh> mesh, double volume, double strength);
GoalPtr coplanar(const std::vector<ON_3dPoint>& pts, double strength);
GoalPtr colinear(const std::vector<ON_3dPoint>& pts, double strength);
GoalPtr cocircular(const std::vector<ON_3dPoint>& pts, double strength);
GoalPtr onCurve(const ON_3dPoint& p, std::shared_ptr<const ON_Curve> curve, double strength, bool hard);
GoalPtr onPlane(const ON_3dPoint& p, const ON_Plane& plane, double strength, bool hard);
GoalPtr onMesh(const ON_3dPoint& p, std::shared_ptr<const ON_Mesh> mesh, double strength, bool hard);
GoalPtr sphereCollide(const std::vector<ON_3dPoint>& pts, double radius, double strength);
// A polyline's bending stiffness: each run of three points wants to be straight.
GoalPtr rod(const std::vector<ON_3dPoint>& pts, double strength, std::shared_ptr<const ON_Geometry> source = {});
// A hinge between two triangles sharing the edge a-b, with tips c and d; rest angle in radians (< 0: the angle now; 0:
// flat).
GoalPtr hinge(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, double rest, double strength);
// Show: a shape handed to the solver as it is (no pull of its own); the solver gives it back with its points moved.
GoalPtr showGoal(std::shared_ptr<const ON_Geometry> shape);
// The points a shape is made of: a point, a point cloud's points, a mesh's vertices (one per place), a polyline's
// points, a line's ends, a NURBS curve's control points.
std::vector<ON_3dPoint> pointsOf(const ON_Geometry& g);

// Where a grabbing hand drags a particle (the live solver's grab): a strong pull to `target`.
GoalPtr grab(const ON_3dPoint& p, const ON_3dPoint& target);

// Length goals for every edge of a mesh (rest = edge length × factor; card N-C: factor 0 pulls each edge to nothing, a
// negative factor keeps the lengths); its naked and corner vertices.
struct MeshSprings {
    std::vector<GoalPtr> goals;
    std::vector<ON_Line> lines;
    std::vector<ON_3dPoint> naked, corners;
};
MeshSprings meshSprings(std::shared_ptr<const ON_Mesh> mesh, double factor, double strength);

// ---- the solver
// Card 72D: what a run reports per kind of goal (Solver::residuals): how many goals, their largest and mean residual.
struct Residual {
    std::string kind;
    int goals = 0;
    double max = 0, mean = 0;
};
// Card 72D: how long Solver::solve may run: at most `steps` iterations, `seconds` (0: no limit), and until `stop` says so
// (asked every few iterations: a window's Stop button, a cancel flag).
struct RunLimit {
    long long steps = 1000;
    double seconds = 0;
    std::function<bool()> stop;
};
struct RunReport {
    long long iterations = 0;  // iterations this run
    std::string stoppedBy;     // "rest", "steps", "time", "stop" or "diverged"
    double lastMove = 0;       // the largest move of a particle in the last iteration
};
// Card 72D: a hand pulling a particle to a place (grabbing with the mouse, or MCP's nodes op=physics action=grab). Shared
// by every solver (the Live Solver node, batch 63's cloth); several can be held at once.
struct Grab {
    int particle = -1;
    ON_3dPoint target;
    double strength = 1000;
};

// Card 77J: how the soft goals' moves are combined each iteration.
//   Average      every goal projected from the same positions, each particle moved by the weighted average of its
//                goals' moves (projection and average; a Jacobi iteration).
//   GaussSeidel  one particle after another, each moved at once to where its goals' weighted moves (read from the
//                positions the particles before it have just taken) balance, over-relaxed 1.5 times in place of momentum.
//                Its rest is the same as Average's (the weighted moves at each particle sum to nothing); a goal that
//                shares its correction among its points (splitsMove) counts how much of it the particle's own step
//                makes, so the step is the Newton step of that balance and a pull travels along a chain in fewer
//                iterations.
enum class Method { Average, GaussSeidel };

struct Settings {
    Method method = Method::Average;
    double momentum = 0.9;     // 0: pure projection; up to 0.99 (bouncy)
    double threshold = 1e-6;   // at rest when no particle moved more than this in an iteration
    int iterations = 1000;     // most iterations a Solver node runs
    double tolerance = 1e-4;   // points nearer than this are one particle
};

class Solver {
public:
    // Sets up particles from the goals (merging points within the tolerance); `previous`, when given and made from goals
    // whose particles start at the same places, keeps its particles where they have got to (a live solver whose
    // strengths changed).
    void setup(std::vector<GoalPtr> goals, const Settings& s, const Solver* previous = nullptr);
    // One iteration. Returns the largest move of a particle.
    double step();
    // Iterations until at rest or `most` iterations; returns how many ran.
    int run(int most);
    void reset();  // back to where the particles started

    const std::vector<ON_3dPoint>& positions() const { return m_pos; }
    const std::vector<ON_3dPoint>& starts() const { return m_start; }
    const std::vector<GoalPtr>& goals() const { return m_goals; }
    // The particles of goal g (one per goal point).
    const std::vector<int>& indices(size_t g) const { return m_index[g]; }
    // The weighted squared moves the goals still want (0 at rest with every goal met).
    double energy() const;
    int iterations() const { return m_iterations; }
    bool atRest() const { return m_atRest; }
    // Card N-A (docs/commands/node_editor_gh.md): the particles have flown off (a pressure or strength too large): one
    // is not a number, or a million times as far from where they started as their start's size.
    bool diverged() const;
    Settings& settings() { return m_settings; }
    // Grabbing a particle: an extra strong pull to `target` while held.
    // (One hand: any other grab is let go.)
    void hold(int particle, const ON_3dPoint& target);
    void release() { m_grabs.clear(); }
    int held() const { return m_grabs.empty() ? -1 : m_grabs.front().particle; }
    // Card 72D: several hands. grab() adds one (or moves the hand already on that particle) and gives its index;
    // moveGrab() drags it; releaseGrab() lets one go (the later ones move down one).
    int grab(int particle, const ON_3dPoint& target, double strength = 1000);
    void moveGrab(int index, const ON_3dPoint& target);
    void releaseGrab(int index);
    const std::vector<Grab>& grabs() const { return m_grabs; }
    // Card 72D: runs until at rest or a limit, and says why it stopped.
    RunReport solve(const RunLimit& limit);
    // Card 72D: each kind of goal's residuals now (in the order the kinds first come), and the largest of them.
    std::vector<Residual> residuals() const;
    double worstResidual() const;
    // Card 72D (batch 63: a pin clicked onto the cloth while it runs): adds a goal to a running solver. Its points join the
    // particles that started where they start (within the tolerance), or become new particles there.
    void addGoal(GoalPtr g);
    // The nearest particle to a line (a view ray), within `radius` of it; -1 when none.
    int nearest(const ON_Line& ray, double radius) const;
    // Each goal's source shape with its points moved (each source once, in the order the goals give them).
    std::vector<std::shared_ptr<ON_Geometry>> shapes() const;
    // Show: every goal's lines and points now.
    void show(std::vector<ON_Line>& lines, std::vector<ON_3dPoint>& points) const;

private:
    std::vector<GoalPtr> m_goals;
    std::vector<std::vector<int>> m_index;
    std::vector<ON_3dPoint> m_pos, m_start;
    std::vector<ON_3dVector> m_vel;
    std::vector<double> m_softWeight;  // card 77J: per particle, the strengths of the soft goals holding it (Gauss-Seidel)
    Settings m_settings;
    int m_iterations = 0;
    bool m_atRest = false;
    std::vector<Grab> m_grabs;
};

// ---- card 72D: helpers the goals share (Physics.cpp)
// The best plane through points (the centroid and the direction they spread least in).
ON_Plane fitPlane(const ON_3dPoint* p, size_t n);
ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c);
// The fold of the hinge p[0]-p[1] with tips p[2], p[3], radians, signed (0: flat).
double dihedral(const ON_3dPoint* p);
// Dragging with the mouse: the plane through the grabbed point facing the view ray, and where a later ray meets it.
ON_Plane dragPlane(const ON_Line& ray, const ON_3dPoint& grabbed);
bool dragTarget(const ON_Line& ray, const ON_Plane& plane, ON_3dPoint& target);

// ---- live solvers, kept between runs of a node (by node id; only one editor's graph uses them)
struct Live {
    Solver solver;
    bool playing = false;
};
// A Live Solver node keeps one per run (a run per branch of its Goals): key = node id × 64 + run.
std::uint64_t liveKey(std::uint64_t node, int run);
Live& live(std::uint64_t key);
// The live solvers of a node (every run's).
std::vector<Live*> livesOf(std::uint64_t node);
// Reset: the node's live solvers forgotten; its next run starts from the goals' own points.
void forgetLives(std::uint64_t node);
// Every live solver (the viewport's grab looks for particles near the mouse in the playing ones).
std::map<std::uint64_t, Live>& lives();

}  // namespace dn::nodes::physics

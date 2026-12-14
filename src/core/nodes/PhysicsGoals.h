// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72D (docs/commands/batch72_node_ecosystem.md, 72D 物理目标库): more goals for the one physics solver (Physics.h).
// No Qt here.
//
// Every goal is a projection: given where its points are now it says where it wants each of them (a move) and how much
// that counts (a weight); the solver averages the moves of all goals per particle (the projection-and-average scheme of
// the public papers on projective dynamics and position-based dynamics). Only the goal concept of Kangaroo 2's public
// documentation was borrowed (stackable goals for one solver); names, code and maths here are our own.
//
// Adding a goal (how batch 63's cloth plugs in): subclass Goal (Physics.h), fill `start` with its points (points of other
// goals that start within the solver's tolerance become the same particle), set `kind` and `strength`, and write
// project(); optionally residual() (its own measure of how far it is from met), `force` (a push that is never met),
// `ramp` (iterations to come in gradually: a seam), `hard` (applied directly after the average). A goal that is "one
// number wants to be in a range" subclasses ConstraintGoal and only writes value(): the projection along its gradient
// is done for it. Bodies to collide with are Body objects (spheres, boxes and cylinders exactly, closed meshes by their
// triangles). Grabbing (Solver::grab), running with limits (Solver::solve) and the residual report (Solver::residuals)
// are the solver's, so the cloth simulation and the Live Solver node drag, stop and report the same way.

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/nodes/Physics.h"

namespace dn::nodes::physics {

// ---- a scalar constraint as a goal: value(p) wanted between lower and upper (lower == upper: an equality). Each
// iteration its points move along the value's gradient by the step that would meet it to first order
// (Δx_i = -(C - target) ∇_i C / Σ|∇_j C|², the constraint projection of position-based dynamics), limited to `maxStep`
// times the size of its points' box so a steep gradient cannot fling them. The gradient is by central differences unless
// gradient() is written.
class ConstraintGoal : public Goal {
public:
    double lower = 0, upper = 0;
    double maxStep = 0.25;
    virtual double value(const ON_3dPoint* p) const = 0;
    // The value's gradient at p. Card 77J: written out (analytic) for the angle sums (Developable, Conical), the fold
    // (No Fold, Mesh Hinges), the polygon area and the G2 curvature; by central differences for any other.
    virtual void gradient(const ON_3dPoint* p, ON_3dVector* g) const;
    // Card 77J: the gradient by central differences whatever the goal (the tests check the written ones against it).
    void numericGradient(const ON_3dPoint* p, ON_3dVector* g) const;
    bool inequality() const override { return lower < upper; }
    bool splitsMove() const override { return true; }  // card 77J: the projection shares the correction along the gradient
    void project(const ON_3dPoint* p, ON_3dVector* move, double* weight) const override;
    // How far value(p) is outside [lower, upper], in the value's own unit (radians, area ...).
    double residual(const ON_3dPoint* p) const override;
};

// ---- bodies to collide with (point against solid): the signed distance to the boundary (negative inside), the nearest
// boundary point and the outward normal there.
class Body {
public:
    virtual ~Body() = default;
    virtual double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const = 0;
    virtual ON_BoundingBox box() const = 0;
};
using BodyPtr = std::shared_ptr<const Body>;
BodyPtr sphereBody(const ON_3dPoint& centre, double radius);
BodyPtr boxBody(const ON_Plane& frame, const ON_Interval& x, const ON_Interval& y, const ON_Interval& z);
// A capped cylinder: its axis from `base` along `axis` (its length the height), radius r.
BodyPtr cylinderBody(const ON_3dPoint& base, const ON_3dVector& axis, double radius);
// A closed mesh: inside by the winding number (the solid angles of its triangles), nearest by its triangles. Null when it
// has no faces.
BodyPtr meshBody(std::shared_ptr<const ON_Mesh> mesh);

// ---- lengths and angles
// The line's length snaps to the nearest of `values` (all >= 0).
GoalPtr lengthSnap(const ON_Line& line, const std::vector<double>& values, double strength);
// Two lines whose angle (radians) should stay between lo and hi; acts only outside.
GoalPtr angleClamp(const ON_Line& a, const ON_Line& b, double lo, double hi, double strength);
// G2 where two curves meet: five points a2, a1, joint, b1, b2 (two before the joint on one curve, two after on the
// other). Three goals: the tangent (a1, joint, b1 in line), the osculating plane (all five in a plane) and the curvature
// (the same on both sides: for polylines the circle through each side's three points, for a degree-d curve's control
// points (d-1)/d·|e1×e2|/|e|³).
std::vector<GoalPtr> g2(const std::vector<ON_3dPoint>& five, int degree, double strength);

// ---- shapes of point sets
// Two point sets (two faces) in parallel planes: each flat, both turned to their average normal.
GoalPtr alignFaces(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b, double strength);
// Point sets (circles) whose fitted circles share one centre (the mean of their centres); each also kept on its circle.
GoalPtr concentric(const std::vector<std::vector<ON_3dPoint>>& sets, double strength);
// Points that move as one rigid piece: they keep their shape, only move and turn (shape matching, with the rotation
// found by the iteration of Müller et al. 2016, "A robust method to extract the rotational part of deformations").
GoalPtr rigid(const std::vector<ON_3dPoint>& pts, double strength, std::shared_ptr<const ON_Geometry> source = {});

// ---- points onto things
GoalPtr onSurface(const ON_3dPoint& p, std::shared_ptr<const ON_Surface> surface, double strength, bool hard);
// A point that snaps to the nearest of `targets` (within `radius`; 0: any distance).
GoalPtr snapToPoints(const ON_3dPoint& p, const std::vector<ON_3dPoint>& targets, double radius, double strength);

// ---- collisions
// Discs of `radius` round the points, kept in `plane` and pushed apart where they overlap (circle packing).
GoalPtr collidePlanar(const std::vector<ON_3dPoint>& pts, double radius, const ON_Plane& plane, double strength);
// Points kept at least `radius` from a curve (pushed out from its nearest point).
GoalPtr collideCurve(const std::vector<ON_3dPoint>& pts, std::shared_ptr<const ON_Curve> curve, double radius, double strength);
// Points kept outside a body, `margin` off its surface. Card 63B: `hard` applies it directly after the averaged step
// (the cloth never ends inside a body).
GoalPtr collideBody(const std::vector<ON_3dPoint>& pts, BodyPtr body, double margin, double strength, bool hard = false);

// ---- mesh goals, one per vertex, face or edge
// Developable: each inner vertex's angle sum 2π (no angle defect: the mesh unrolls flat without stretching).
std::vector<GoalPtr> meshDevelopable(std::shared_ptr<const ON_Mesh> mesh, double strength);
// Conical (Liu et al. 2006): at each inner vertex of four quads, the alternate angle sums equal (ω1 + ω3 = ω2 + ω4);
// with Planarize the faces round each vertex touch one cone (offset panels stay flat).
std::vector<GoalPtr> meshConical(std::shared_ptr<const ON_Mesh> mesh, double strength);
// Isothermal: each quad towards a square of its own size and turn in its plane (a conformal grid, curvature lines of
// equal spacing both ways).
std::vector<GoalPtr> meshIsothermal(std::shared_ptr<const ON_Mesh> mesh, double strength);
// No fold-through: across each inner edge the faces fold at most `maxFold` radians (they never fold over each other).
std::vector<GoalPtr> meshNoFold(std::shared_ptr<const ON_Mesh> mesh, double maxFold, double strength);
// Hinges on inner edges: every inner edge (or only those along `edges`, when given), its fold wanting `angles` (radians:
// one for all, or one per edge given; empty: the fold it has now; 0 flat). Kind "Hinge".
std::vector<GoalPtr> meshHinges(std::shared_ptr<const ON_Mesh> mesh, const std::vector<ON_Line>& edges, const std::vector<double>& angles,
                                double strength, double tolerance);
// A polygon (its points in order) that wants an area (< 0: the area it has now).
GoalPtr polygonArea(const std::vector<ON_3dPoint>& pts, double area, double strength);

// ---- measures (tests, the Mesh Check node, MCP)
// Each face's planarity: its corners' largest distance from their best plane (0 for triangles).
std::vector<double> facePlanarity(const ON_Mesh& m);
// Each inner (topology) vertex's angle defect 2π − Σ angles, radians; naked vertices are left out. `which` gets their
// topology indices when given.
std::vector<double> angleDefects(const ON_Mesh& m, std::vector<int>* which = nullptr);
// Each inner vertex of four quads: (ω1 + ω3) − (ω2 + ω4), radians.
std::vector<double> conicalDefects(const ON_Mesh& m);
// A polygon's area: the length of its vector area (half the sum of the cross products round it).
double polygonAreaOf(const ON_3dPoint* p, size_t n);

}  // namespace dn::nodes::physics

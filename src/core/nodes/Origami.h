// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72E (docs/commands/batch72_node_ecosystem.md, 72E 折纸和可展结构): origami and developable structures. No Qt here.
//
// A crease pattern is a flat mesh: its faces are the panels, every inner edge is a crease (mountain, valley) or a panel
// edge that stays flat (a facet that may bend a little, or a stiff seam inside one panel). Only the concepts of the
// public descriptions of origami add-ons were borrowed (fold a crease pattern by a fold amount, the usual tessellations,
// thick panels, hinges, glue tabs); the maths is the public literature's (Maekawa's and Kawasaki's theorems, the rigid
// folding of a vertex as the closure of rotations about its creases, the constant ratio of tan(ρ/2) over the folding of
// a flat-foldable degree-4 vertex), and names and code are our own.
//
// Folding: each crease gets a coefficient c (signed: + mountain, - valley) from the rigid folding of its vertices, so a
// fold amount s gives every crease ρ = 2·atan(s·c), the same motion a rigid-foldable pattern (Miura-ori) really has. The
// panels are placed by turning each about its creases from a fixed panel (exact when the pattern folds rigidly), then the
// 72D goals solver (hinges, panel lengths and flatness, bendable facets) relaxes what does not close.

#include <memory>
#include <string>
#include <vector>

#include "core/nodes/Physics.h"
#include "opennurbs.h"

namespace dn::nodes::origami {

// What an edge of the pattern is. Panel: an edge inside a flat panel (a quad cut in two), kept flat and stiff. Facet: a
// panel edge that may bend a little (a pleated hypar's trapezoids). Auto: a crease whose mountain or valley is chosen
// (Maekawa's |M - V| = 2 at each vertex, and at a flat-foldable vertex of four the odd one out between its two smallest
// sectors).
enum class Type { Valley = -1, Panel = 0, Mountain = 1, Facet = 2, Auto = 3, Boundary = 4 };

struct Edge {
    int a = -1, b = -1;   // vertices; a -> b runs round `left` counter-clockwise (seen from the top)
    int left = -1, right = -1;  // faces; right is -1 on the boundary
    Type type = Type::Auto;
    double coef = 0;      // tan(ρ/2) per unit of the fold amount (signed: + mountain)
    double full = 0;      // the fold it was given (a folded mesh's), radians; 0: none
};

struct VertexCheck {
    int vertex = -1;
    int degree = 0;          // creases at it (panel and facet edges left out)
    int maekawa = 0;         // mountains - valleys
    double kawasaki = 0;     // |the alternate sector angles' sum - π|, radians
    bool flatFoldable = false;
    bool rigid = true;       // its creases close as rotations with the signs assigned
};

struct Pattern {
    std::vector<ON_3dPoint> pts;          // flat, in the local XY plane
    std::vector<ON_3dPoint> given;        // where they were given (world; the folded mesh's places when it was folded)
    std::vector<std::vector<int>> faces;  // counter-clockwise seen from +Z
    std::vector<Edge> edges;
    ON_Xform toWorld = ON_Xform::IdentityTransformation;  // local XY -> the pattern's plane
    bool fromFolded = false;   // made from a folded mesh (its folds gave the types and `full`)
    std::vector<VertexCheck> checks;
    std::vector<std::string> warnings;
    double size = 1;  // the diagonal of its box
    int innerVertex(int v) const;  // -1 on the boundary
    std::vector<int> boundaryLoop() const;  // the outline's vertices in order
};

// ---- making a pattern
// From a mesh and lines along its edges. A flat mesh is a crease pattern: Mountain, Valley and Flat (facets) lines pick
// the edges along them (a line may run along several edges); the other inner edges are chosen (Auto). A mesh that is
// not flat is a folded shape: its folds give mountain and valley (folds under half a degree: facets) and the full fold
// angles, and it is unfolded flat face by face. Flip turns the sheet over (mountain <-> valley).
bool makePattern(const ON_Mesh& mesh, const std::vector<ON_Line>& mountain, const std::vector<ON_Line>& valley, const std::vector<ON_Line>& flat,
                 bool flip, double tol, Pattern& out, std::string& why);

// ---- the usual patterns (flat sheets in the XY plane, from the origin): the mesh and its creases by type.
struct Sheet {
    ON_Mesh mesh;
    std::vector<ON_Line> mountain, valley, panel, facet, autos;
};
// Miura-ori: nx × ny parallelograms of sides `a` (along X) and `b` at `angle` (radians, from X): zigzag columns, straight rows.
Sheet miura(int nx, int ny, double a, double b, double angle);
// Yoshimura: rows of triangles `w` wide, rows `h` apart, every other row offset by w/2 (half triangles at the ends).
Sheet yoshimura(int nx, int ny, double w, double h);
// Waterbomb: cells w × h, each two diagonals and a middle line (a waterbomb base), every other row offset by w/2. The
// lines between rows are chosen (Auto).
Sheet waterbomb(int nx, int ny, double w, double h);
// Diagonal grid (a pleated hypar): concentric squares `rings` round the centre of a square of side `size` crossed by its
// two diagonals; the rings alternate, the diagonals are chosen (Auto), each ring's trapezoids are cut in two by a facet.
Sheet diagonalGrid(int rings, double size);

// ---- folding
struct FoldSettings {
    double fold = 0.5;       // 0 flat .. 1 the most fold
    double maxFold = ON_PI;  // the largest crease's fold at fold 1 (a folded mesh's own folds: theirs)
    double hinge = 1;        // the creases' strength
    double panel = 10;       // panels: lengths, diagonals and flatness
    double bend = 0.2;       // facets: how much they resist bending
    int iterations = 2000;
    double seconds = 10;
    int fixedFace = -1;      // the panel that stays put (-1: the one nearest the middle)
    bool wrap = false;       // the sheet rolled into a tube, its left and right edges joined
};
struct FoldResult {
    std::shared_ptr<ON_Mesh> mesh;   // folded, world
    std::vector<double> angles;      // per edge: the fold reached (radians; boundary 0)
    std::vector<double> targets;     // per edge: the fold asked
    std::vector<physics::GoalPtr> goals;  // what was solved (a Solver or Live Solver can take them on)
    std::vector<physics::Residual> residuals;
    std::string stoppedBy;
    long long iterations = 0;
    double worstHinge = 0;  // radians
    std::vector<ON_Line> mountain, valley;  // the creases where they ended
    std::vector<std::string> warnings;
};
FoldResult fold(const Pattern& p, const FoldSettings& s);
// The fold each crease asks at fold amount f (radians, per edge).
std::vector<double> foldTargets(const Pattern& p, double f, double maxFold);
// The panels turned about the creases by `angles` from `fixedFace` (each vertex the mean of its panels' places), local.
std::vector<ON_3dPoint> placePanels(const Pattern& p, const std::vector<double>& angles, int fixedFace);
// The signed fold of edge e for vertex places `pts` (+ mountain), radians.
double foldAngle(const Pattern& p, const std::vector<ON_3dPoint>& pts, int e);
int middleFace(const Pattern& p);

// ---- making
// Thick panels: each face a closed slab `thickness` thick (Side -1 under, 0 centred, 1 over the face), set back `gap`/2
// from each crease (not from the outline).
std::vector<std::shared_ptr<ON_Mesh>> thickPanels(const ON_Mesh& folded, const std::vector<ON_Line>& creases, double thickness, double gap, int side,
                                                  double tol);
// Hinges at the creases. Knuckles: `count` cylinders of diameter `size` along each crease, `gap` apart. Grooves: a V of
// depth `size` cut along each crease of a flat sheet `thickness` thick (its top face on the creases, `up` its normal) on
// the side that closes (valley: from the top, mountain: from the bottom; `sign` -1 valley, 1 mountain), opening `angle`
// (radians: the fold it closes at).
std::vector<std::shared_ptr<ON_Mesh>> knuckles(const std::vector<ON_Line>& creases, double size, int count, double gap);
std::vector<std::shared_ptr<ON_Mesh>> grooves(const std::vector<ON_Line>& creases, const std::vector<int>& sign, const ON_3dVector& up, double thickness,
                                              double depth, double angle);
// Living-hinge slots: `count` slots of width `size` along each crease, `gap` bridges between them (closed polylines).
std::vector<ON_Polyline> slots(const std::vector<ON_Line>& creases, const ON_3dVector& up, double size, int count, double gap);
// Glue tabs on outline edges (each a closed polyline outside the edge): `width` deep, ends drawn in at `angle`.
ON_Polyline glueTab(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& outward, double width, double angle);

}  // namespace dn::nodes::origami

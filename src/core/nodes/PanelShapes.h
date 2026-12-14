// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Panels, math shapes, structures, learning and CSV for the node editor (docs/commands/panels_shapes_nodes.md; batch 23
// card C). The geometry and the numbers, without Qt and without nodes: KindsPanelShapes.cpp turns them into node kinds.
//
//   Panels     uv cells of a pattern (diamond, quad, triangles, brick bond, hexagons) inside the unit square, cut at its
//              edges; mapped onto a surface by the kinds.
//   Shapes     points of math surfaces (Klein bottle, Möbius strip ...) on a u x v grid.
//   Structure  space truss, diagrid and quad truss members as lines, and their nodes.
//   Learn      k-means, Gaussian mixture, linear and polynomial regression, nearest-neighbour classification.
//   CSV        reading and writing comma (or other) separated text.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::nodes::psl {

// ---------------------------------------------------------------- panels
enum class Pattern { Diamond, Quad, TriangleA, TriangleB, Staggered, Hexagon };

using Polygon2 = std::vector<ON_2dPoint>;

// The cells of a pattern on a grid of `nu` x `nv` cells, in normalized (u, v): 0 to 1 each way. Cells crossing the
// square's edge are cut at it; with `edges` false they are left out instead (only whole cells). Each cell runs
// anticlockwise in (u, v).
std::vector<Polygon2> patternCells(Pattern p, int nu, int nv, bool edges);
// The part of a convex or other polygon inside [0,1] x [0,1] (Sutherland-Hodgman); fewer than 3 points when none.
Polygon2 clipToUnitSquare(const Polygon2& poly);
double area(const Polygon2& poly);  // signed: more than 0 anticlockwise

// The plane through points that fits them best (Newell's normal through their average), and the points moved onto it.
ON_Plane bestPlane(const std::vector<ON_3dPoint>& pts);
std::vector<ON_3dPoint> flatten(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane);
// How far the farthest point is from the plane.
double planarity(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane);
// A mesh of one convex panel (a fan from its first corner), with normals.
ON_Mesh* panelMesh(const std::vector<ON_3dPoint>& corners);

// ---------------------------------------------------------------- math shapes
enum class Shape { Klein, Mobius, Enneper, Boy, Dini, TorusKnot, Helicoid, Catenoid, HyperbolicParaboloid, Scherk, Sphere, Torus };

struct ShapeParams {
    double a = 1;  // per shape: Möbius width, torus major radius, knot tube radius, helicoid turns, Dini turns ...
    double b = 1;  // torus minor radius, helicoid pitch, catenoid height ...
    int p = 2, q = 3;  // torus knot windings
};

// A point of the shape at normalized (u, v) in [0,1] x [0,1] (each shape's own ranges inside), unit size.
ON_3dPoint shapePoint(Shape s, double u, double v, const ShapeParams& sp);
// `rows` x `columns` points: grid[row][column], u along a row (columns >= 2, rows >= 2).
std::vector<std::vector<ON_3dPoint>> shapeGrid(Shape s, int columns, int rows, const ShapeParams& sp);
// A mesh through the grid (quads; faces with a corner repeated become triangles, empty ones are dropped).
ON_Mesh* gridMesh(const std::vector<std::vector<ON_3dPoint>>& grid);

// ---------------------------------------------------------------- structure
struct Members {
    std::vector<ON_Line> a, b, c;      // per kind: top / bottom / web; chords / struts / diagonals; diagonals / rings / -
    std::vector<ON_3dPoint> nodes;
};
// A two-layer space truss: `top` is a grid (top[j][i], (nu+1) x (nv+1) points), `bottom` the cells' points under it
// (bottom[j][i], nu x nv). Members: top chords (a), bottom chords between neighbouring cells (b), and each bottom point
// to its cell's four top corners (c). Nodes: the top points, then the bottom ones.
Members spaceTruss(const std::vector<std::vector<ON_3dPoint>>& top, const std::vector<std::vector<ON_3dPoint>>& bottom);
// A diagrid on a grid of points (grid[j][i]): one diagonal of each cell, so the diagonals make diamonds through the
// points whose i + j is even (a); with `rings`, lines along each row between those points (b). Nodes: those points.
Members diagrid(const std::vector<std::vector<ON_3dPoint>>& grid, bool rings);
// Frames along a polyline of stations that turn as little as they can (double reflection), starting with an up
// direction (world Z, or X when the path starts along Z). Each frame: origin at the station, X sideways, Y up, Z along.
std::vector<ON_Plane> parallelFrames(const std::vector<ON_3dPoint>& stations, const std::vector<ON_3dVector>& tangents);
// A box truss along frames: four corners per frame (width along X, height along Y), chords between stations (a),
// the square at each station (b), one diagonal per side panel, alternating (c). Nodes: the corners, station by station.
Members quadTruss(const std::vector<ON_Plane>& frames, double width, double height);

// ---------------------------------------------------------------- learn
using Vec3 = std::array<double, 3>;

// A small random-number source that gives the same numbers on every machine for a seed.
struct Random {
    std::uint64_t s;
    explicit Random(std::uint64_t seed) : s(seed * 6364136223846793005ULL + 1442695040888963407ULL) {}
    std::uint64_t next();
    double uniform();  // [0, 1)
};

struct Clusters {
    std::vector<int> labels;     // per item: its cluster (0 ...)
    std::vector<Vec3> centres;   // per cluster
    std::vector<double> weights;      // Gaussian mixture: each cluster's share; k-means: its share of the items
    std::vector<double> probability;  // Gaussian mixture: per item, how likely its cluster is (k-means: 1)
    int iterations = 0;
};
// k-means with k-means++ starting centres from `seed`; stops when no label changes or after `iterations` rounds.
// Fewer distinct items than k: k is lowered to that (a warning in the node).
Clusters kMeans(const std::vector<Vec3>& data, int k, int iterations, std::uint64_t seed);
// A Gaussian mixture fitted by expectation-maximization (full 3 x 3 covariances, kept from collapsing), started from
// k-means; each item labelled with its most likely component.
Clusters gaussianMixture(const std::vector<Vec3>& data, int k, int iterations, std::uint64_t seed);

struct Fit {
    std::vector<double> coefficients;  // c0 + c1 x + c2 x^2 ...
    double r2 = 0;                     // the share of Y's variance the fit explains (1: exact)
    bool ok = false;
    std::string why;
};
// The least-squares polynomial of `degree` through (x, y) (degree 1: a straight line).
Fit polynomialFit(const std::vector<double>& x, const std::vector<double>& y, int degree);
double evaluate(const Fit& f, double x);

// For each query: the label most of its k nearest training items have (a tie goes to the label whose tied items are
// nearer altogether); `nearest` gets the distance to the nearest training item.
std::vector<int> nearestNeighbours(const std::vector<Vec3>& training, const std::vector<int>& labels, const std::vector<Vec3>& queries,
                                   int k, std::vector<double>* nearest = nullptr);

// ---------------------------------------------------------------- CSV
// Rows of cells; quoted cells may hold the separator, quotes ("" for one) and line breaks. A last empty line is no row.
std::vector<std::vector<std::string>> parseCsv(const std::string& text, char separator);
std::string writeCsv(const std::vector<std::vector<std::string>>& rows, char separator);
// "," ";" "tab" (or "\t") "|" "space": the separator meant; 0 when it is not one character.
char separatorOf(const std::string& s);
// A path DNURBS may write to: absolute, not a folder, in a folder that exists. False and `why` otherwise.
bool writablePath(const std::string& path, std::string& why);

// ---------------------------------------------------------------- display colour
// A colour the node preview draws a point (or curve) in, carried on the geometry as a user string ("#rrggbb").
void setDisplayColour(ON_Geometry& g, const ON_Color& c);
bool displayColour(const ON_Geometry& g, ON_Color& c);
// Our own palette for clusters: distinct colours, repeating after twelve.
ON_Color clusterColour(int i);

// The English words of this card's node names, ports and categories, each wrapped for translation (for the tests).
const std::vector<std::string>& panelShapeWords();

}  // namespace dn::nodes::psl

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Terrain (docs/commands/terrain.md, batch 15): a piece of ground as a grid of heights, shaped with brushes.
//
// A terrain is an ordinary mesh object (a quad for each cell, its points row by row) carrying a mark in its geometry's
// user strings: the grid (corner, spacing, points along x and y) and the cells' painted colours. Rhino reads it as a
// plain mesh with some user text; DNURBS reads the heights back from the mesh's points. Brushes change the heights
// (only the points under the brush), painting changes the colours shown for cells (display only: no materials).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct GrayImage;
struct DisplayMesh;

// About a million cells at most (1 km x 1 km at 1 m); more is refused with a hint to make the cells larger.
constexpr long kTerrainMaxCells = 1000000;

// Points [i0, i1] x [j0, j1] of a terrain that changed (empty when i1 < i0).
struct TerrainRange {
    int i0 = 0, j0 = 0, i1 = -1, j1 = -1;
    bool empty() const { return i1 < i0 || j1 < j0; }
    void add(const TerrainRange& r);
};

struct Terrain {
    double x0 = 0, y0 = 0;  // the corner with the smallest x and y
    double dx = 1, dy = 1;  // the cells' size along x and y
    int nx = 0, ny = 0;     // points along x and y (one more than cells)
    std::vector<double> z;  // ny rows of nx heights, the row at y0 first
    // Each cell's paint, (nx - 1) x (ny - 1) row by row: 0 none, k the colour palette[k - 1]. Empty: nothing painted.
    std::vector<std::uint8_t> paint;
    std::vector<ON_Color> palette;

    long long cells() const { return (long long)(nx - 1) * (ny - 1); }
    bool valid() const { return nx >= 2 && ny >= 2 && dx > 0 && dy > 0 && z.size() == size_t(nx) * size_t(ny); }
    size_t index(int i, int j) const { return size_t(j) * size_t(nx) + size_t(i); }
    double& at(int i, int j) { return z[index(i, j)]; }
    double at(int i, int j) const { return z[index(i, j)]; }
    ON_3dPoint point(int i, int j) const { return ON_3dPoint(x0 + i * dx, y0 + j * dy, at(i, j)); }
    double width() const { return (nx - 1) * dx; }
    double length() const { return (ny - 1) * dy; }
    bool contains(double x, double y) const;
    // The height at (x, y), between the four points round it (clamped to the edges).
    double heightAt(double x, double y) const;
    // Where a line of sight first meets the ground (from `ray.from` towards `ray.to` and beyond); nothing when it misses.
    std::optional<ON_3dPoint> hit(const ON_Line& ray) const;
    double lowest() const;
    double highest() const;
    std::uint8_t paintAt(int ci, int cj) const;
    // The palette entry for a colour (added when new; 0 when the palette is full).
    std::uint8_t colourIndex(const ON_Color& c);
    TerrainRange all() const { return {0, 0, nx - 1, ny - 1}; }
};

// The grid for a width and length with cells of about `cell` (each side divided evenly); nothing (with `why`) when it
// has no area or would have more than kTerrainMaxCells.
struct TerrainGrid {
    int nx = 0, ny = 0;
    double dx = 1, dy = 1;
};
std::optional<TerrainGrid> terrainGrid(double width, double length, double cell, std::string* why = nullptr);
// A flat terrain over the rectangle from (x0, y0), `height` high.
Terrain flatTerrain(double x0, double y0, const TerrainGrid& grid, double height);

// ---- as a mesh object
// The mesh of a terrain, marked as one (its grid and paint in the geometry's user strings).
ON_Mesh terrainMesh(const Terrain& t);
// The points (and normals) of `range` and the mark brought up to date in a mesh made by terrainMesh (sculpting: only the
// points under the brush change).
void updateTerrainMesh(ON_Mesh& mesh, const Terrain& t, const TerrainRange& range);
// The terrain a mesh object is; nothing when it is not one (no mark, or the mesh no longer fits it).
std::optional<Terrain> terrainOf(const ON_Geometry& g);
bool isTerrain(const ON_Geometry& g);
// Drawing a terrain quickly (sculpting replaces it at every move): its display mesh straight from the grid (quads, the
// mesh's own normals) and its outline, the grid's border, without working out the mesh's edges.
DisplayMesh terrainDisplayMesh(const ON_Mesh& terrain);
std::vector<ON_3dPoint> terrainBorder(const ON_Mesh& terrain);
// TerrainToMesh: the same mesh without the mark (a plain mesh).
ON_Mesh plainTerrainMesh(const ON_Mesh& terrain);

// ---- brushes (TerrainSculpt)
enum class TerrainBrush { Raise, Lower, Smooth, Flatten, Level, Noise };
const char* terrainBrushName(TerrainBrush b);
std::optional<TerrainBrush> terrainBrushNamed(const std::string& name);
struct BrushSettings {
    TerrainBrush kind = TerrainBrush::Raise;
    double radius = 10;     // model units
    double strength = 0.5;  // 0..1
    double falloff = 0.5;   // 0: a hard edge, 1: soft from the middle out
    double level = 0;       // Level's height
};
// How much of a dab reaches a point `d` from its middle: 1 inside the hard core, easing to 0 at the radius.
double brushWeight(double d, double radius, double falloff);
// One dab at (x, y). `target`: Flatten's height (where the stroke began). `reverse` (Shift): Raise lowers, Lower raises,
// Noise turns over, Smooth sharpens.
TerrainRange sculptDab(Terrain& t, const BrushSettings& s, double x, double y, double target, bool reverse);
// Dabs along a drag from one place to the next, a quarter of the radius apart (the first place already dabbed).
TerrainRange sculptStroke(Terrain& t, const BrushSettings& s, const ON_2dPoint& from, const ON_2dPoint& to, double target,
                          bool reverse);

// ---- paint (TerrainPaint): the cells whose middle is within `radius`, given colour index `index` (0 takes it off).
struct TerrainPaintColour {
    const char* name;
    ON_Color colour;
};
const std::vector<TerrainPaintColour>& terrainPaintColours();  // Grass, Soil, Road, Water
TerrainRange paintDab(Terrain& t, double x, double y, double radius, std::uint8_t index);
TerrainRange paintStroke(Terrain& t, const ON_2dPoint& from, const ON_2dPoint& to, double radius, std::uint8_t index);
// The painted cells in their colours, one mesh a colour, and the unpainted rest (colour UnsetColor), for drawing; empty
// for a terrain with nothing painted (drawn as any mesh). Made once per geometry.
std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> terrainColourPieces(const std::shared_ptr<const ON_Geometry>& g);

// ---- making terrains
// TerrainFromHeightmap: a picture's grey values from `low` (black) to `high` (white) over the rectangle from (x0, y0),
// one point a pixel (fewer when that would pass kTerrainMaxCells). Row 0 of the picture is the far (largest y) edge.
std::optional<Terrain> terrainFromImage(const GrayImage& img, double x0, double y0, double width, double length, double low,
                                        double high, std::string* why = nullptr);
// TerrainFromContours / TerrainFromPoints: a terrain over the points' extent (nothing beyond it), cells of about `cell`;
// the points joined into triangles seen from above and each grid point given the height of the triangle it lies in.
std::optional<Terrain> terrainFromSamples(const std::vector<ON_3dPoint>& points, double cell, std::string* why = nullptr);
// Points along curves (each keeps its height), about `spacing` apart.
std::vector<ON_3dPoint> curveSamples(const std::vector<const ON_Curve*>& curves, double spacing);

// ---- TerrainFlatten: the ground inside a closed curve (or within Width/2 of an open one: a road) made the curve's
// height; outside it the ground meets the old ground at Slope degrees (by slope), or eases back over Blend (by width).
struct FlattenSettings {
    bool bySlope = true;
    double slope = 30;   // degrees
    double blend = 5;    // model units
    double width = 0;    // an open curve's width (0: a closed curve's inside)
};
std::optional<TerrainRange> flattenToCurve(Terrain& t, const ON_Curve& c, const FlattenSettings& s, std::string* why = nullptr);

}  // namespace dn

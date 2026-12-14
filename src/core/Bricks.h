// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Bricks (docs/commands/bricks.md, batch 23): an object turned into a buildable model of studded building blocks.
//
// The steps, each on its own here so the tests can check them without a window:
//   1. Cells: the object filled solid on a grid of one stud pitch across and one brick (or plate) height up, each cell with
//      a colour (the object's display colour, or the nearest vertex colour; cells inside take the nearest outside colour),
//      snapped to a palette of named brick colours (bricksFromMeshes).
//   2. Layout: each layer's cells covered by the largest standard bricks of one colour (1x1 to 2x8), joints staggered
//      against the layer below so the layers hold together: a greedy pass, then a randomised pass that re-lays small
//      areas and keeps a change when the model has fewer separate parts, fewer weak spots (a single brick-to-brick link
//      holding a part on) or more links (layoutBricks).
//   3. Checks: every cell covered exactly once by a brick of its colour (checkLayout); separate, floating and weakly held
//      parts found (brickStability).
//   4. Output: closed solids with studs (or light meshes), the parts list and its CSV, the build steps.
// No Qt; the commands are in commands/BricksCommands.cpp, the node in nodes/KindsBricks.cpp.
//
// Written from the general idea of laying bricks greedily and then improving the layout at random to join it up (as
// published papers on brick sculptures describe); no other program's code is used.

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct DisplayMesh;

// ---- sizes (millimetres for the standard ones; Units scales them all)
struct BrickDims {
    double pitch = 8.0;      // stud to stud
    double brickH = 9.6;     // a brick's height without its studs
    double plateH = 3.2;     // a plate's
    double studD = 4.8;      // a stud's diameter
    double studH = 1.7;      // and height
    double gap = 0.2;        // a brick is this much smaller than its studs' pitch both ways (play between neighbours)
    // All sizes times `f`.
    BrickDims scaled(double f) const;
};
enum class BrickMode { Bricks, Plates };
const char* brickModeName(BrickMode m);  // "Bricks", "Plates"

// The standard sizes, short side first: 1x1, 1x2, 1x3, 1x4, 1x6, 1x8, 2x2, 2x3, 2x4, 2x6, 2x8.
const std::vector<std::pair<int, int>>& brickSizes();
bool isBrickSize(int w, int d);  // either way round

// ---- colours
struct BrickColour {
    std::string name;  // English ("Red"); shown through the translator
    ON_Color colour;
    bool own = false;  // added by the user
};
// The built-in colours (about twenty common brick colours, by name).
const std::vector<BrickColour>& standardBrickColours();
// The palette index nearest a colour (by how different they look: CIE Lab distance); -1 for an empty palette.
int nearestBrickColour(const std::vector<BrickColour>& palette, const ON_Color& c);
// A colour's name in the interface's language (built-in names translated; own colours as they are).
std::string brickColourShown(const BrickColour& c);
std::string brickHex(const ON_Color& c);  // "#rrggbb"

// ---- the cells
struct BrickGrid {
    int nx = 0, ny = 0, nz = 0;
    std::vector<std::int16_t> cells;  // palette index, -1 empty; x fastest, then y, then z (the layer)
    BrickGrid() = default;
    BrickGrid(int x, int y, int z) : nx(x), ny(y), nz(z), cells(size_t(x) * size_t(y) * size_t(z), -1) {}
    bool inside(int i, int j, int k) const { return i >= 0 && j >= 0 && k >= 0 && i < nx && j < ny && k < nz; }
    size_t index(int i, int j, int k) const { return (size_t(k) * size_t(ny) + size_t(j)) * size_t(nx) + size_t(i); }
    int at(int i, int j, int k) const { return inside(i, j, k) ? cells[index(i, j, k)] : -1; }
    void set(int i, int j, int k, int colour) { cells[index(i, j, k)] = std::int16_t(colour); }
    size_t filled() const;
};

// Where the cells sit in the model: cell (i, j, k) is the box from origin + (i * pitch, j * pitch, k * layer) on.
struct BrickPlacement {
    ON_3dPoint origin = ON_3dPoint::Origin;
    double pitch = 8;
    double layer = 9.6;
};

// Meshes filled solid with cells of `place` (pitch across, layer up; the origin is set here: the meshes' lowest corner,
// so the model stands on its lowest point), each cell coloured from its mesh: the nearest vertex colour when the mesh
// has them, else the mesh's colour; snapped to `palette`. Empty, with `why`, when nothing fills or there are too many
// cells.
struct BrickSource {
    const ON_Mesh* mesh = nullptr;
    ON_Color colour = ON_Color(200, 200, 200);
};
BrickGrid bricksFromMeshes(const std::vector<BrickSource>& meshes, const std::vector<BrickColour>& palette, BrickPlacement& place,
                           std::string* why = nullptr);
constexpr size_t kBrickMaxCells = 1500000;

// ---- the layout
struct Brick {
    int x = 0, y = 0, z = 0;  // its lowest cell
    int w = 1, d = 1;         // studs along x and along y
    int colour = 0;           // palette index
    bool covers(int i, int j) const { return i >= x && i < x + w && j >= y && j < y + d; }
};
struct BrickLayoutSettings {
    int iterations = 1000;  // the randomised pass's tries (0: the greedy pass alone)
    bool stagger = true;    // joints staggered against the layer below (off: the largest brick wherever it fits)
    unsigned seed = 1;
    // Long work: how far (0..1); false stops (the best so far is kept).
    std::function<bool(double)> progress;
};
std::vector<Brick> layoutBricks(const BrickGrid& g, const BrickLayoutSettings& s = {});
// Empty when every cell is covered by exactly one brick of its colour and standard size, no brick sits over an empty
// cell or outside the grid; otherwise what is wrong first.
std::string checkLayout(const BrickGrid& g, const std::vector<Brick>& bricks);

// How the bricks hold together: two bricks in neighbouring layers are linked when one sits on the other (shared studs).
struct BrickStability {
    int parts = 0;          // separate pieces (bricks linked to each other)
    int floating = 0;       // pieces with no brick on the bottom layer
    int weak = 0;           // links that alone hold a piece on (taking it away splits the model)
    size_t links = 0;       // brick-to-brick links
    std::vector<int> floatingBricks;               // the bricks of the floating pieces
    std::vector<std::pair<int, int>> weakLinks;    // (lower, upper) brick of each weak link
    std::vector<int> partOf;                       // each brick's piece (0: the one with the most bricks)
};
BrickStability brickStability(const BrickGrid& g, const std::vector<Brick>& bricks);
// What the randomised pass makes smaller (parts first, then weak links, then fewer links and more bricks).
double brickLayoutCost(const BrickStability& s, size_t bricks);

// ---- parts
struct BrickPart {
    int w = 1, d = 1;  // short side first
    bool plate = false;
    std::string colour;  // the English name
    ON_Color rgb;
    int count = 0;
};
// Bricks counted by size, kind and colour; the largest first, then by colour name.
std::vector<BrickPart> countParts(const std::vector<Brick>& bricks, const std::vector<BrickColour>& palette, bool plates);
void addParts(std::vector<BrickPart>& into, const std::vector<BrickPart>& more);  // summed, sorted as countParts
// "Count,Size,Kind,Color,Hex\n3,2x4,Brick,Red,#c91a09\n..." (English names, for a spreadsheet).
std::string partsCsv(const std::vector<BrickPart>& parts);
// What a brick object carries (its user string kBrickPartsKey): "2x4 Brick Red #c91a09 3;1x1 Plate White #f4f4f4 1".
std::string encodeParts(const std::vector<BrickPart>& parts);
std::vector<BrickPart> decodeParts(const std::string& text);
constexpr const char* kBrickPartsKey = "DNURBS.Bricks";
constexpr const char* kBrickStepKey = "DNURBS.BrickStep";    // the layer it belongs to, 1 up
constexpr const char* kBrickModelKey = "DNURBS.BrickModel";  // which Bricks run made it

// ---- geometry, in the model
// One brick (or plate) as a closed solid with its studs, its lowest corner's cell at `at` (the box is gap/2 in from it).
std::unique_ptr<ON_Brep> brickSolid(int w, int d, bool plate, const BrickDims& dims, const ON_3dPoint& at);
// A light mesh of it: its box and studs (8 sides each).
ON_Mesh brickMesh(int w, int d, bool plate, const BrickDims& dims, const ON_3dPoint& at, int studSides = 8);
// The preview: one display mesh a colour (boxes with low studs), in the model.
std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> brickPreviewMeshes(
    const std::vector<Brick>& bricks, const std::vector<BrickColour>& palette, const BrickDims& dims, const BrickPlacement& place,
    bool plates);
// A built brick's display mesh (16-sided studs), handed to the display so it does not mesh hundreds of solids itself.
std::shared_ptr<const DisplayMesh> brickDisplayMesh(int w, int d, bool plate, const BrickDims& dims, const ON_3dPoint& at);
// Where a brick's lowest cell is in the model.
ON_3dPoint brickCorner(const Brick& b, const BrickPlacement& place);

}  // namespace dn

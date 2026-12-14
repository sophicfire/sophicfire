// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Voxel objects (docs/commands/voxel.md, batch 18): DNURBS's own kind of object made of cells, each with a colour.
//
// A voxel object is a mesh object (its Blocky mesh: the faces showing, same-colour neighbours on one plane merged, its
// points coloured) carrying DNURBS user data (DnVoxelData): the cells, their palette, the display gap and the cells'
// place in the model (the user data's own transform, so a move, turn or scale of the mesh carries the cells along).
// Rhino opens it as the coloured mesh; DNURBS reads the cells back. The cells are drawn from the user data (one mesh a
// colour, made once per change), with the gap between blocks, and only in the display (the Blocky mesh has none).
//
// Cells are whole numbers (i, j, k); cell (i, j, k) fills [i, i+1] x [j, j+1] x [k, k+1] in the object's own space, which
// `toWorld` puts in the model (a cell size scale, then the place). VoxelEdit's base plate is the own space's k = 0 floor.
// The rewrite of the user's DONG VOXEL (Voxel/dong-voxel-v9.html) in C++: its image steps (the background guessed from
// the picture's border, the depth from the distance to the outline, median-cut colours), its hollow and fill, and its
// project files ("dong-voxel" JSON) read in. Its per-block meshes and OBJ writer are not used: here the cells are one
// object drawn in one go.

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct DisplayMesh;

// A picture in colour, row 0 at the top (VoxelFromImage).
struct RgbaImage {
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;  // 0xAARRGGBB, width * height, row by row
    std::uint32_t at(int x, int y) const { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
};

// About two million cells at most in one object (a hint to use larger cells beyond that).
constexpr size_t kVoxelMaxCells = 2000000;

struct VoxelGrid {
    // Cell -> its colour (an index into palette).
    std::unordered_map<std::uint64_t, std::uint16_t> cells;
    std::vector<ON_Color> palette;
    // The own space into the model (cell size, place); the identity puts 1-unit cells at the origin.
    ON_Xform toWorld = ON_Xform::IdentityTransformation;
    // The gap between blocks as drawn (a fraction of a cell, 0 to 0.5); display only.
    double gap = 0;

    // Cells' whole numbers are kept within about +-1 million.
    static std::uint64_t key(int i, int j, int k);
    static void unkey(std::uint64_t key, int& i, int& j, int& k);
    size_t size() const { return cells.size(); }
    bool empty() const { return cells.empty(); }
    bool has(int i, int j, int k) const { return cells.count(key(i, j, k)) != 0; }
    std::optional<std::uint16_t> at(int i, int j, int k) const;
    void set(int i, int j, int k, std::uint16_t colour) { cells[key(i, j, k)] = colour; }
    bool erase(int i, int j, int k) { return cells.erase(key(i, j, k)) != 0; }
    // The palette entry for a colour (added when new).
    std::uint16_t colourIndex(const ON_Color& c);
    ON_Color colourOf(std::uint16_t index) const;
    // The smallest and largest cell numbers (false when there are no cells).
    bool bounds(int lo[3], int hi[3]) const;
    // How many cells have each palette entry (palette.size() counts).
    std::vector<size_t> counts() const;
    // The palette entry most cells have (0 with no cells).
    std::uint16_t mostUsed() const;
    // The length of a cell's side in the model (its own x direction through toWorld).
    double cellSize() const;
    // A model point in the own space, and back.
    ON_3dPoint toLocal(const ON_3dPoint& p) const;
    ON_3dPoint toModel(const ON_3dPoint& p) const { return toWorld * p; }
    // Palette entries no cell uses dropped (the cells renumbered).
    void compactPalette();
};

// The own space of a new object: cells of `cellSize` along `plane`'s axes, the plate's middle at its origin.
ON_Xform voxelPlacement(const ON_Plane& plane, double cellSize);

// ---- the object
// The Blocky mesh (the faces showing; with `merge` same-colour neighbours on one plane joined into rectangles), in the
// model, its points coloured; the one for one palette entry only when `onlyColour` >= 0. Empty for no cells.
ON_Mesh voxelBlockyMesh(const VoxelGrid& g, bool merge = true, int onlyColour = -1);
// The object's mesh: the Blocky mesh carrying the cells (DnVoxelData). Empty (no faces) for no cells.
ON_Mesh voxelObjectMesh(const VoxelGrid& g);
// The cells a geometry carries; nothing when it is not a voxel object (no user data, or the mesh is no longer the one the
// cells were saved with: edited as a mesh since).
std::optional<VoxelGrid> voxelOf(const ON_Geometry& geometry);
bool isVoxel(const ON_Geometry& geometry);
// Drawing: the blocks in their colours, one display mesh a colour (in the model), made once per geometry. With a gap,
// every block showing is drawn whole and smaller; without one, the Blocky faces. Empty for anything else.
std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> voxelDisplayPieces(const std::shared_ptr<const ON_Geometry>& g);

// ---- picking cells
struct VoxelHit {
    int cell[3] = {0, 0, 0};    // the cell hit (on the plate: the plate cell, k = 0)
    int normal[3] = {0, 0, 1};  // the face it came in through (towards the viewer)
    bool onPlate = false;       // missed the cells and met the base plate's floor
    ON_3dPoint point = ON_3dPoint::UnsetPoint;  // where, in the model
    // The cell a new block goes in: the one beyond the face hit, or the plate's cell.
    void placeCell(int out[3]) const;
};
// The first cell along the line of sight (from `ray.from` through `ray.to`), else the base plate (`plateSize` cells
// square round the own space's origin, 0: none) where the line crosses its floor.
std::optional<VoxelHit> voxelRayHit(const VoxelGrid& g, const ON_Line& ray, int plateSize);

// ---- whole-object edits
// VoxelHollow: cells with all six neighbours taken removed; how many.
size_t voxelHollow(VoxelGrid& g);
// VoxelFill: empty cells no path from outside reaches (through empty cells, face to face) filled with `colour`; how many.
size_t voxelFill(VoxelGrid& g, std::uint16_t colour);
// Cells in the box from `a` to `b` (both included): set to `colour` (add), taken away (remove) or recoloured where taken
// (paint). How many changed.
enum class VoxelBoxAction { Add, Remove, Paint };
size_t voxelBox(VoxelGrid& g, const int a[3], const int b[3], VoxelBoxAction action, std::uint16_t colour);
// The cells `moved` (keys) shifted by (di, dj, dk), over whatever is there; the keys they have now.
std::vector<std::uint64_t> voxelMove(VoxelGrid& g, const std::vector<std::uint64_t>& moved, int di, int dj, int dk);

// ---- VoxelFromImage (the user's DONG VOXEL "auto" mode)
enum class VoxelImageShape { Round, Relief, Flat };
const char* voxelImageShapeName(VoxelImageShape s);
struct VoxelImageSettings {
    int resolution = 40;  // cells along the picture's longer side
    int thickness = 10;   // cells through, at most
    int colours = 12;     // at most this many colours (median cut)
    VoxelImageShape shape = VoxelImageShape::Round;
    bool centered = true;  // the thickness both ways from the middle (else all behind the front)
    double gap = 0.08;
};
// The colour most of the picture's border has (DONG VOXEL: its background, left out).
ON_Color imageBackground(const RgbaImage& img);
// Median cut: at most `n` colours standing for these.
std::vector<ON_Color> medianCut(std::vector<ON_Color> colours, int n);
// The picture standing up in the own space's x-z plane (its width along x, its height up z), the thickness along -y
// (towards the front view's viewer), its bottom middle at the origin. Empty, with `why`, when nothing stands out from
// the background.
VoxelGrid voxelsFromImage(const RgbaImage& img, const VoxelImageSettings& s, std::string* why = nullptr);

// ---- VoxelFromObjects: closed (or nearly closed) meshes filled solid, each with its colour. A cell is in when its middle
// is inside: the winding number counted by the faces crossed along lines through the cells (along x, y and z; the
// majority decides, so a small hole does not leak). `cellSize` in model units. Empty with `why` when too many cells.
VoxelGrid voxelsFromMeshes(const std::vector<std::pair<const ON_Mesh*, ON_Color>>& meshes, double cellSize,
                           std::string* why = nullptr);

// ---- VoxelToMesh
// Blocky: one mesh a colour (merged faces), in the model, with that colour.
std::vector<std::pair<ON_Color, ON_Mesh>> voxelBlockyMeshes(const VoxelGrid& g);
// Solids (fix 2026-11-17, the user: "VoxelToMesh should make solid objects"): closed polysurfaces of planar faces.
// Cubes: every cell its own closed box, in its colour. Blocky: one closed solid for each connected piece of one colour
// (cells joined face to face), its showing faces on one plane merged into rectangles; the rectangles' sides split where
// a neighbouring face has a corner, so neighbours share whole edges; where two blocks of a piece touch only along an edge
// that edge is doubled (one for each block), keeping each solid closed. Each with its colour, in the model.
struct VoxelSolid {
    ON_Color colour;
    std::unique_ptr<ON_Brep> brep;
};
std::vector<VoxelSolid> voxelCubeSolids(const VoxelGrid& g);
std::vector<VoxelSolid> voxelBlockySolids(const VoxelGrid& g);
// The closed planar-face solid of one piece's cells (all of `piece`, whatever their colours); null when it has none.
std::unique_ptr<ON_Brep> voxelPieceSolid(const VoxelGrid& piece);

// ---- VoxelEdit's state, for the Voxel panel (docs/commands/voxel.md, fix 2026-11-17): what the running VoxelEdit shows
// now (its mode, colour, the object's palette and the colours added, sizes). Set by VoxelEdit at each prompt; the panel
// changes it by typing VoxelEdit's options (Mode=, Color=, AddColor=, CellSize=, GridSize=, Gap=, Hollow, Fill, ToMesh).
struct VoxelEditState {
    int mode = 0;  // 0 Place, 1 Remove, 2 Paint, 3 Box, 4 Move
    ON_Color colour = ON_Color(214, 120, 72);
    std::vector<ON_Color> palette;  // the object's colours (from a picture, or used so far)
    std::vector<ON_Color> own;      // colours added by the user (AddColor, or a colour typed that is not in the palette)
    double cellSize = 1;
    bool cellSizeFixed = false;  // the object has blocks: its cells keep their size
    int gridSize = 24;
    double gap = 0;
    size_t blocks = 0;
};
const VoxelEditState& voxelEditState();

// ---- the user's DONG VOXEL project files ({"format": "dong-voxel", "palette": [...], "gap": ..., "voxels": [{x, y, z, r,
// g, b, hex}]}, y up). Read: the cells turned so its y is the model's z (its blocks are centred on whole numbers), the
// palette kept (and any colour the cells add), the gap kept. Nothing, with `why`, when it is not one.
bool looksLikeDongVoxel(const std::string& text);
std::optional<VoxelGrid> readDongVoxel(const std::string& text, std::string* why = nullptr);
// Written in the same format (for DONG VOXEL to open).
std::string writeDongVoxel(const VoxelGrid& g);

}  // namespace dn

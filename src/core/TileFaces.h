// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TileFaces (docs/commands/subd_nodes_tiles.md): every face of a low-poly cage (a SubD's control net or a mesh) gets a
// small "tile unit" mesh fitted into it, the way the publicly described idea of filling each face of a coarse mesh with
// a 3D unit works. Our own take: the unit lives in the box 0..1 x 0..1 x 0..1; its x and y run across the face, its z
// through the thickness. Each face makes a cell of 8 corners: its 4 corners (the "floor", moved by Offset along the
// vertex normals) and the same corners moved a further Thickness along them (the "roof"). A unit point (u, v, w) goes to
// the trilinear blend of the cell's corners, so the unit's box corners land exactly on the cell's corners and tiles of
// neighbouring faces meet along their shared sides.
//
// The seamless rule (card TILE-LIB): a unit is an open low-poly quad cage whose cuts on the box's four sides (x = 0, x = 1,
// y = 0, y = 1) match, so the tiles of neighbouring faces weld into one surface, which is then smoothed as one
// (Catmull-Clark, TileOptions::level). A unit whose four cuts are the same and mirror-symmetric ("any") joins on any
// quad cage, whichever way its faces turn and however many faces meet at a point; one whose opposite cuts match
// ("grid") joins where the faces run one way (Align), as on a plane, a cylinder or a torus; one with no cuts is a
// "standalone" piece in each face. At the cage's open border the cuts are capped.
//
// The tile library: about forty units made in code (tileBuiltInNames, TileUnits.cpp) and the person's own, saved from
// a mesh into <settings>/tiles/<name>.json + <name>.obj (DNURBS_SETTINGS_DIR, else ~/Library/Application Support/
// Sophicfire). No Qt here.

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// ---- the cage: points, faces (each a loop of point indices, anticlockwise seen from outside) and a normal per point.
struct TileCage {
    std::vector<ON_3dPoint> pts;
    std::vector<ON_3dVector> normals;  // unit, one per point
    std::vector<std::vector<int>> faces;
};
// A SubD's control net as a cage: with `smooth`, each point on its limit surface and the limit surface's normal there;
// otherwise the control points and the mean of the normals of the faces round each.
TileCage tileCageOfSubD(const ON_SubD& s, bool smooth);
// A mesh as a cage: points at one place joined (its topology vertices), quads and triangles as they are.
TileCage tileCageOfMesh(const ON_Mesh& m);
// The normals of a cage's points as the mean of the normals of the faces round each (area weighted).
void tileCageNormals(TileCage& c);

// ---- the cell of one face and the morph into it
struct TileCell {
    // c[0..3]: the floor (face corners, c[0] at u=v=0, c[1] at u=1, c[2] at u=v=1, c[3] at v=1); c[4..7] the roof above
    // each in the same order.
    std::array<ON_3dPoint, 8> c;
};
// The point of the cell at unit coordinates (u, v, w): trilinear (bilinear on floor and roof, then along w).
ON_3dPoint tileMorph(const TileCell& cell, const ON_3dPoint& uvw);
// A face's cell: corners `corners` (3 or 4, the fourth repeated for a triangle) turned by `quarterTurns` (each moves
// the start one corner on), mirrored across u when `mirror` (the corner order runs the other way round, so the tile is
// a mirror image), floor `offset` and roof `offset + thickness` along the point normals.
TileCell tileCell(const TileCage& cage, const std::vector<int>& face, int quarterTurns, bool mirror, double offset, double thickness);

// ---- options and the tiling
struct TileOptions {
    double thickness = 1.0;
    double offset = 0.0;
    int rotate = 0;              // 0, 90, 180 or 270 degrees: where each tile starts on its face
    bool rotateAlternate = false; // every other face turned a further 90 degrees
    bool flipAlternate = false;  // every other face's tile mirrored
    bool smooth = false;         // a SubD: corners on its limit surface (else its control net)
    bool weld = true;            // points where tiles meet joined
    bool triangles = true;       // three-sided faces tiled too (the unit's v = 1 side drawn into the third corner)
    bool asSubD = false;         // the result as a SubD (its control net the tiles' mesh)
    int level = 0;               // the welded mesh smoothed as one: Catmull-Clark this many times (0: as it is; at most 4)
    bool align = true;           // each face's start corner turned so u and v run the same way as its neighbours'
    bool randomRotate = false;   // each face turned a random quarter (after Align; Truchet units)
    unsigned seed = 1;           // RandomRotate's
    bool caps = true;            // the cuts on the cage's open border closed
    bool splitQuads = false;     // every face first split into quads (its middle to its sides' middles): triangles and
                                 // n-gons tiled too, sides still matching
};
struct TileResult {
    ON_Mesh mesh;
    int tiles = 0;      // faces given a tile
    int skipped = 0;    // faces left without one (n-gons; triangles when Triangles=No)
    int welded = 0;     // points joined by Weld
    int capped = 0;     // border sides capped
};
// The faces taken in turn: which ones count as "every other" (a face's neighbours across its sides get the other mark
// where they can; a cage whose faces cannot be marked that way all round gets the best a walk across it gives).
std::vector<char> tileAlternation(const TileCage& cage);
// Every face of the cage with the unit fitted in. The unit is in the box 0..1^3 (tileNormalized).
TileResult tileFaces(const TileCage& cage, const ON_Mesh& unit, const TileOptions& o);

// The cage with every face split into quads (each n-sided face into n: its middle, its sides' middles, its corners).
TileCage tileSplitQuads(const TileCage& cage);
// Catmull-Clark subdivision of a mesh of quads and triangles, `levels` times (open edges and edges of more than two
// faces kept as creases). The result is all quads.
ON_Mesh tileCatmullClark(const ON_Mesh& m, int levels);

// ---- seams and checks
// A unit's cuts on the four sides. Side 0 is y = 0 (t along x), 1 is x = 1 (t along y), 2 is y = 1 (t along -x),
// 3 is x = 0 (t along -y); w is z. Neighbouring faces run along a shared side the opposite way, so side a meets side b
// where a's (t, w) is b's (1 - t, w).
struct TileSeam {
    std::string kind;      // "any", "grid", "standalone" or "open" (a cut that does not match)
    std::string why;       // for "open": which side does not match which, in words
    int points[4] = {0, 0, 0, 0};  // the cut's points on each side
    int loose = 0;         // open edges not on a side (holes inside the box)
};
TileSeam tileSeamCheck(const ON_Mesh& unit);
// The faces closing a unit's cut on side s (its own points, welded to the unit's), facing out of the box.
ON_Mesh tileCap(const ON_Mesh& unit, int side);
// A tiled mesh's soundness: open edges, edges of more than two faces, faces twice over, separate pieces.
struct TileMeshCheck {
    int faces = 0, points = 0;
    int naked = 0, nonManifold = 0, duplicates = 0, pieces = 0;
    bool closed() const { return naked == 0 && nonManifold == 0 && duplicates == 0; }
};
TileMeshCheck tileMeshCheck(const ON_Mesh& m);
// The least gap between the separate pieces (strands, rings, courses) of a unit tiled on a flat 4 x 4 grid of unit
// faces with options `o` (Thickness 1 and Level 2 give a gap in face widths): points of one piece near another's
// surface, signed (below 0: inside the other piece, they cut into each other). One piece only: a large gap.
struct TileClearance {
    int pieces = 0;
    double gap = 1e9;
};
TileClearance tileClearance(const ON_Mesh& unit, const TileOptions& o);
// The units made of strands or rings (weaves, knit, chain mail, cables, wire): the ones tileClearance is for.
std::vector<std::string> tileStrandUnits();

// ---- the library
struct TileUnitInfo {
    std::string name;      // id ("weave_plain")
    std::string title;     // English title ("Plain Weave"); the window translates it
    std::string category;  // English ("Weave", "Lattice" ... "Standalone")
    std::string note;      // English, a line on how it joins
    bool alternate = false;   // wants RotateAlternate (over and under from face to face)
    bool random = false;      // wants RandomRotate (Truchet)
};
// The built-in units in the picker's order.
const std::vector<TileUnitInfo>& tileBuiltInInfo();
const TileUnitInfo* tileBuiltInInfoOf(const std::string& name);
// The categories in order (English).
const std::vector<std::string>& tileCategories();
// The built-in units' names ("honeycomb" ...), in the picker's order.
const std::vector<std::string>& tileBuiltInNames();
// Its English title ("Honeycomb"); the window translates it.
std::string tileBuiltInTitle(const std::string& name);
// A built-in unit's mesh (in the box 0..1^3); nothing for an unknown name.
std::optional<ON_Mesh> tileBuiltIn(const std::string& name);
// A mesh scaled into the box 0..1^3 by its bounding box (a flat side stays at 0.5). False when it has no faces.
bool tileNormalized(const ON_Mesh& in, ON_Mesh& out);
// A mesh as a unit: as it is when it lies inside the box 0..1^3 already (a built-in or saved unit), else normalized.
// Empty when it has no faces.
ON_Mesh tileUnitMesh(const ON_Mesh& in);

// The folder of the person's own units: <settings>/tiles (set to another one for the tests; empty: the usual one).
std::string tileUserFolder();
void setTileUserFolder(const std::string& folder);
// The person's own units' names (sorted).
std::vector<std::string> tileUserNames();
// Saves `mesh` (normalized first) as the unit `name` (letters, digits, spaces, - and _). False with `why`. `seam`, when
// given, gets the saved unit's seam check (tileSeamCheck).
bool saveUserTile(const std::string& name, const ON_Mesh& mesh, std::string& why, TileSeam* seam = nullptr);
// A unit by name: a built-in one, else the person's own (read from its file). Nothing when there is none.
std::optional<ON_Mesh> tileUnit(const std::string& name);
// Built-in names then the person's own.
std::vector<std::string> tileAllNames();

// Points closer than `tol` joined (the faces kept, ones left with fewer than three corners dropped). Gives how many
// points were joined into others.
int weldMeshPoints(ON_Mesh& m, double tol);

// A simple mesh text (OBJ: "v x y z" and "f a b c [d]" lines, 1-based) written and read back.
std::string meshToObj(const ON_Mesh& m);
bool meshFromObj(const std::string& text, ON_Mesh& m);

}  // namespace dn

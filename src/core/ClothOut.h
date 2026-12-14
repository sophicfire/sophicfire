// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 63C (docs/commands/batch63_pattern_cloth.md, "63C 结果：SubD、NURBS、厚度、裁片"): what comes out of the cloth of
// cards 63A / 63B (core/Pattern.h, core/Cloth.h). No Qt here: the ClothBake, ClothStretchMap and PatternsOut commands and
// MCP's cloth op=bake / op=stretch / op=patterns_out all use this.
//
// - Setting the shape (ClothBake): the pieces' kept results (63B's meshes on the 布料 layer) welded where the seams pair
//   their points, each piece's triangles paired into four-sided faces where they make good ones (Balloon's Inflate does the
//   same), every seam's edges creased: one SubD, as Balloon's output is. It can be made NURBS (one patch a control face)
//   and thickened by each piece's thickness: the SubD's shell (OffsetSubD's solid: the net moved in along its normals, the
//   rim closed, the rim creased).
// - Staying linked: the result keeps the pieces and seams it came from (object user text, as History keeps parents) and is
//   made again in place by the next ClothBake. A piece whose curve changed since its result was kept (its flat places no
//   longer match its mesh) is draped again first, starting from its last result (ClothRunOptions::fromLast), not from the
//   placement.
// - The stretch map: each triangle's stretch against its rest (its flat lengths times the piece's shrink), the largest of its
//   three edges', written on the result as user text DNURBS.ClothStretch and shown in colours on the mesh (white about
//   right, red stretched, pale grey-blue squashed): the "fast and beautiful" rule, not engineering.
// - Patterns out (PatternsOut): a surface or polysurface cut along its edges between faces (each face a piece, each shared
//   edge a seam), or the cloth's results (each piece, its segments and seams from 63A): each piece pressed flat with Squish,
//   its stitch line, the cut line a seam allowance outside it (Offset), notches across the allowance at each seam's middle
//   (the same place on both pieces of a seam), the piece's name and its seams' numbers; laid out in a row on the 裁片 layer,
//   one group a piece; written to DXF (LWPOLYLINE, LINE and TEXT on the layers CUT, SEAM, NOTCH and TEXT).
//
// Clean room: pattern words (seam allowance, notches) are the trade's own; Marvelous Designer only as public tutorials
// describe it.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Cloth.h"
#include "core/SubDNet.h"

namespace dn {

// ---- the result's flat places ---------------------------------------------------------------------------------------------

// A piece's points placed where `last` (its kept result, with flat places as texture coordinates) has them: each flat
// point found in the last flat mesh by its place in the piece's box (so a piece made wider starts from the old drape made
// wider). False when `last` keeps no flat places.
bool clothStartFromLast(const ClothPieceMesh& pm, const ON_Mesh& last, std::vector<ON_3dPoint>& out);
// Whether a piece's kept result still matches the piece as it is meshed now (same points, same flat places).
bool clothResultCurrent(const ClothPieceMesh& pm, const ON_Mesh& result);

// ---- the stretch map ---------------------------------------------------------------------------------------------------------

constexpr const char* kClothStretchKey = "DNURBS.ClothStretch";  // per triangle, in the mesh's order (a fraction: 0.03 = 3%)
struct ClothStretchMap {
    std::vector<double> triangle;  // the largest edge stretch of each triangle (len / rest - 1)
    double max = 0, min = 0, mean = 0;
    bool ok = false;               // the mesh keeps flat places
};
// Each triangle's stretch against its rest (the flat lengths kept on the mesh times `shrink`).
ClothStretchMap clothStretchOf(const ON_Mesh& result, double shrink);
// The map's colour for a stretch.
ON_Color clothStretchColour(double stretch);
// The mesh coloured by its stretch (each point the mean of its triangles') and marked to be drawn in its colours.
bool paintClothStretch(ON_Mesh& m, double shrink);
// The map taken off (colours and mark).
void unpaintClothStretch(ON_Mesh& m);
bool clothStretchShown(const Object& o);
// The per-triangle values written on a result object (its user text), from its mesh as it is.
bool writeClothStretch(Document& doc, ObjectId result);
struct ClothStretchRun {
    int shown = 0, hidden = 0;
    double max = 0, mean = 0;
    std::string words;
};
// On or off on these results (none: every result); `on` unset: off when any is shown, else on. Inside an undo step.
ClothStretchRun setClothStretchMap(Document& doc, const std::vector<ObjectId>& results, std::optional<bool> on);

// ---- setting the shape (ClothBake) --------------------------------------------------------------------------------------------

// The pieces as one net: points welded where seams pair them, triangles paired into quads, seam edges creased.
struct ClothNet {
    SubDNet net;
    std::vector<int> pieceOfPoint;                    // the first piece each point came from
    std::vector<std::pair<int, int>> seamEdges;       // the seams' edges (smaller point first)
    int quads = 0, triangles = 0;
    std::vector<std::string> unwelded;                // seams whose points do not pair one to one (left open)
};
ClothNet clothNet(const ClothMeshing& m, const std::vector<std::vector<ON_3dPoint>>& points);

constexpr const char* kClothBakeKey = "DNURBS.ClothBakeOf";        // the pieces' ids, comma separated
constexpr const char* kClothBakeSeamsKey = "DNURBS.ClothBakeSeams";  // the seams' names, comma separated
constexpr const char* kClothBakeOptionsKey = "DNURBS.ClothBake";     // "output=subd;thickness=yes"

struct ClothBakeOptions {
    bool nurbs = false;      // NURBS (a polysurface), else SubD
    bool thickness = false;  // the shell, each piece's thickness
    bool redrape = false;    // drape again (from the last results) even when they are current
    ClothRunOptions run;     // for draping (params from the document)
    double seconds = 60;
};
struct ClothBakeResult {
    bool ok = false;
    std::string why;
    ObjectId object = 0;
    bool replaced = false;   // the linked result made again in place
    bool draped = false;     // the cloth was draped first (missing or changed results, or Redrape)
    bool fromLast = false;   // ... starting from the last results
    long long iterations = 0;
    std::vector<std::string> drapedBecause;
    int controlPoints = 0, faces = 0, quads = 0, triangles = 0, creases = 0, seamEdges = 0, seamEdgesCreased = 0;
    double thickness = 0;    // the largest used
    int brepFaces = 0;
    std::vector<std::string> pieces, seams, unwelded;
    double maxStretch = 0, meanStretch = 0;
    std::string words;
};
// The shape set: the results draped when needed, the net made, the SubD (or NURBS) added or made again in place on the 布料
// layer, linked to its pieces and seams. Inside the open undo step.
ClothBakeResult bakeCloth(Document& doc, const ClothBakeOptions& o);
// The baked result of the pattern (any object linked to pieces), else null.
const Object* clothBakeOf(const Document& doc);
bool isClothBake(const Object& o);
// What a bake is linked to: its pieces' ids and seams' names.
std::vector<ON_UUID> clothBakePieces(const Object& o);
std::vector<std::string> clothBakeSeams(const Object& o);
Info clothBakeInfo(const ClothBakeResult& r);

// ---- patterns out (PatternsOut) ---------------------------------------------------------------------------------------------------

struct PatternsOutOptions {
    double allowance = 10;  // the seam allowance (model units)
    bool notches = true;
    double notch = 0;       // a notch's length (0: 0.8 of the allowance, at least something)
};
struct PatternOut {
    std::string name;
    std::vector<ON_3dPoint> stitch;  // the stitch line (closed: last == first), flat, laid out
    std::vector<ON_3dPoint> cut;     // the cut line, the allowance outside it
    struct Notch {
        ON_3dPoint a, b;  // across the allowance, from the cut line in
        int seam = 0;
    };
    std::vector<Notch> notches;
    struct Label {
        ON_3dPoint at;
        std::string text;
        bool name = false;  // the piece's name (else a seam's number)
    };
    std::vector<Label> labels;
    std::vector<int> seams;          // the seam numbers on it
    double areaBefore = 0, areaAfter = 0;  // the piece on the surface / the flat stitch outline's
    double longer = 0, shorter = 0;  // Squish's: the most an edge got longer / shorter (a share)
    int folded = 0;
};
struct PatternsOutResult {
    bool ok = false;
    std::string why;
    std::string from;                 // "surface" or "cloth" (or "mesh")
    std::vector<PatternOut> pieces;
    int seams = 0;
    double areaBefore = 0, areaAfter = 0, longer = 0, shorter = 0;
    std::vector<ObjectId> made;
    std::string words;
};
// A surface or polysurface cut along its edges between faces: each face a piece (named "<name>.N"), each shared edge a seam.
PatternsOutResult patternsFromBrep(const ON_Brep& b, const std::string& name, const PatternsOutOptions& o, double tol);
// The cloth's kept results: each piece, its seams by the pattern's seams (numbered in allSeams' order).
PatternsOutResult patternsFromCloth(const Document& doc, const PatternsOutOptions& o);
// A mesh as one piece (no seams).
PatternsOutResult patternsFromMesh(const ON_Mesh& m, const std::string& name, const PatternsOutOptions& o, double tol);
// From these objects (a surface, polysurface, a cloth bake or result, a mesh; none: the cloth's results), laid out in a row
// to the right of the model; added to the 裁片 layer (one group a piece) when `add`. Inside the open undo step.
PatternsOutResult patternsOut(Document& doc, const std::vector<ObjectId>& from, const PatternsOutOptions& o, bool add);
constexpr const char* kPatternsOutLayer = "裁片";
// The patterns as DXF text (R2000: LWPOLYLINE cut and stitch lines, LINE notches, TEXT names and seam numbers).
std::string patternsDxf(const PatternsOutResult& r, ON::LengthUnitSystem units);
bool writePatternsDxf(const PatternsOutResult& r, const std::string& path, ON::LengthUnitSystem units, std::string* why = nullptr);
// A DXF read back: its entities by kind and by layer.
struct DxfCount {
    int polylines = 0, lines = 0, texts = 0, other = 0;
    std::map<std::string, int> layers;   // entities on each layer
    std::vector<std::string> textValues;
    bool ok = false;                     // SECTION ENTITIES ... EOF found
};
DxfCount countDxf(const std::string& text);
Info patternsOutInfo(const PatternsOutResult& r);

}  // namespace dn

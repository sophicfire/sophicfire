// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 63A (docs/commands/batch63_pattern_cloth.md, "63A 版片和缝线"): pattern pieces and seams, the data and the
// geometry questions about them; no solving yet (63B).
//
// - A piece is an ordinary closed planar curve on the "版片" layer, marked with a PatternPiece (Object::pattern): its
//   name ("前片"), type (cloth or rigid), shrink or grow, up or down force, colour, thickness, grain line, its segments
//   and where it is placed in 3D.
// - Segments: the curve split at its corners (and at points the user adds). Each has a lasting id within its piece and a
//   name ("seg1", or one of its own: "领口"); addressed as "前片.seg1" / "前片.领口". After the curve is edited the
//   segments are found again by where they lie on it (as card 60A follows faces): a segment found keeps its id and name,
//   one not found is said lost, never given to another.
// - Two places: the curve lies flat on the 版片 layer (its 2D place); its 3D placement is a copy of the curve on the
//   "版片摆放" layer (the placement proxy), moved with the gumball like any object. The proxy's own frame (Object::frame) is
//   the placement frame; the proxy is the piece mapped from the piece's frame to it, made again when the piece changes.
// - Seams: one segment against one or more segments (one-to-many), aligned by arc length (a point at a fraction of A's
//   length meets the point at the same fraction of B's chained length), reversible, with a strength and a kind (only
//   recorded, for batch 68). A seam is kept on its A side's piece.
// - Pins, supports and the solver's parameters come from WEINKLE files and are kept as data for 63B.
// - Saved in the 3dm as DNURBS's own user data on the curve (PatternData; Rhino sees only the curves) and the document
//   text DNURBS.Cloth (parameters and supports).
//
// Clean room: the features and data follow the user's own DONG WEINKLE v15 (its JSON project format); Marvelous
// Designer only as public tutorials describe it (pieces, seams, arrangement). Names and code are our own.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ObjectInfo.h"

namespace dn {

// ---- the data -------------------------------------------------------------------------------------------------------

struct PatternSegment {
    int id = 0;            // lasting within its piece; seg numbers are never used again
    std::string name;      // "seg1", or a name of its own
    double start = 0;      // where it starts on the curve: a fraction of the curve's length from the curve's start
    double length = 1;     // its length as a fraction of the curve's (start + length may pass 1: over the curve's seam)
    // Where it lay when last followed, in the piece's box (0..1 on each axis of its frame), to find it again.
    ON_3dPoint from = ON_3dPoint::Origin, mid = ON_3dPoint::Origin, to = ON_3dPoint::Origin;
    bool operator==(const PatternSegment&) const = default;
};

struct SeamSide {
    ON_UUID piece = ON_nil_uuid;  // the piece's object (Object::uuid)
    int segment = 0;              // the segment's id
    bool operator==(const SeamSide& o) const { return piece == o.piece && segment == o.segment; }
};

struct PatternSeam {
    std::string name;           // "seam1": unique in the document
    SeamSide a;                 // on the piece that keeps the seam
    std::vector<SeamSide> b;    // one or more segments, chained in order
    bool reversed = false;      // A's start meets the chain's end
    double strength = 1;        // 0..1 (63B)
    std::string kind = "plain";  // plain, overlock, french, flat_felled, topstitch ... (batch 68; only recorded)
    std::string source;         // the WEINKLE seam id it came from
    bool operator==(const PatternSeam&) const = default;
};

struct PatternPin {
    std::string name;      // "pin1"
    int particle = -1;     // WEINKLE's particle index (its own grid; 63B pins the nearest of its own instead)
    ON_3dPoint target = ON_3dPoint::Origin;  // world, where it holds
    std::string source;
    bool operator==(const PatternPin&) const = default;
};

struct PatternPiece {
    std::string name;
    bool rigid = false;         // cloth, or rigid (a frame the cloth hangs on: WEINKLE's ring)
    double shrink = 1;          // rest lengths times this: 0.6 (shrinks) .. 1.4 (grows)
    double force = 0;           // up (+) or down (-), WEINKLE's scale (-800 .. 800)
    ON_Color color = ON_Color(245, 245, 245);
    double thickness = 0.5;     // model units (63C)
    std::optional<double> grain;  // the grain line's angle in degrees from the piece frame's x axis; none: the long side
    std::string fabric;           // card 68A: a fabric preset's id (data/garment/fabrics.json); empty: none (63B's cloth)
    bool autoCorners = true;    // split at corners (WEINKLE files give their edges instead)
    double cornerDegrees = 20;  // a turn sharper than this is a corner
    std::vector<ON_3dPoint> cuts;  // split points the user added, in the piece's box (0..1)
    std::vector<PatternSegment> segments;  // in order along the curve
    int nextSegment = 1;
    std::vector<std::string> gone;  // segment names lost to edits (the last 16)
    ON_UUID proxy = ON_nil_uuid;    // the placement copy on 版片摆放
    ON_Plane placement = ON_Plane::UnsetPlane;  // the 3D frame (the proxy's frame when last seen)
    std::vector<PatternSeam> seams;  // the seams whose A side is on this piece
    std::vector<PatternPin> pins;
    std::string source;              // the WEINKLE panel id
    // Not saved: the geometry the segments were last followed on (the step-end hook follows a changed curve).
    std::shared_ptr<const ON_Geometry> followed;
};

// The document's cloth data (DNURBS.Cloth): WEINKLE's solver parameters and supports, kept for 63B.
struct ClothSupport {
    std::string name, type = "sphere";  // sphere, box, cylinder
    bool visible = true;
    ON_3dPoint position = ON_3dPoint::Origin;   // world (z up)
    ON_3dVector size = ON_3dVector(120, 120, 120);  // along x, y, z (z up)
    ON_3dVector rotation = ON_3dVector::ZeroVector;  // WEINKLE's Euler XYZ (radians, its y-up frame), kept as read
    std::string source;
};
struct ClothParams {
    double meshDensity = 40, seamStrength = 0.88, stiffness = 0.86, damping = 0.905;
    std::vector<ClothSupport> supports;
};

constexpr const char* kPatternLayer = "版片";
constexpr const char* kPlacementLayer = "版片摆放";
constexpr const char* kProxyKey = "DNURBS.PatternOf";  // the proxy's user text: its piece's id
// A seam whose two sides differ by more than this fraction of the longer is shown yellow and said.
constexpr double kSeamMismatch = 0.05;

// ---- finding --------------------------------------------------------------------------------------------------------

const PatternPiece* pieceOf(const Object& o);
std::vector<const Object*> pieceObjects(const Document& doc);  // in the order made (by id)
const Object* pieceNamed(const Document& doc, const std::string& name);  // exact, then any case
const Object* pieceByUuid(const Document& doc, const ON_UUID& id);
// The piece a placement proxy belongs to (null for other objects).
const Object* pieceOfProxy(const Document& doc, const Object& proxy);
const Object* proxyOf(const Document& doc, const Object& piece);
const PatternSegment* segmentOf(const PatternPiece& p, int id);
// "前片.领口", "前片.seg2", "前片.2" (the segment's id): the piece's object and the segment's id; false with `why`.
bool parseSegmentRef(const Document& doc, const std::string& ref, ObjectId& piece, int& segment, std::string* why = nullptr);
std::string segmentRefName(const Document& doc, const SeamSide& s);  // "前片.seg1" ("?" for a lost one)
// Every seam with the piece that keeps it.
struct SeamAt {
    ObjectId piece = 0;
    const PatternSeam* seam = nullptr;
};
std::vector<SeamAt> allSeams(const Document& doc);
std::optional<SeamAt> seamNamed(const Document& doc, const std::string& name);
// The layers, made when missing (index); -1 when the document has none and `make` is false.
int patternLayer(Document& doc, bool make = true);
int placementLayer(Document& doc, bool make = true);
int findPatternLayer(const Document& doc);
int findPlacementLayer(const Document& doc);

// ---- geometry -------------------------------------------------------------------------------------------------------

// Closed and planar (within the tolerance); false with `why` otherwise.
bool isPatternCurve(const ON_Geometry& g, double tol, std::string* why = nullptr);
// The segments the curve has now, following `old`'s (ids and names kept for those found again; `nextId` advanced for new
// ones; `lost` the names of old ones not found).
std::vector<PatternSegment> followSegments(const ON_Curve& c, const ON_Plane& frame, const PatternPiece& old, int& nextId,
                                           std::vector<std::string>* lost = nullptr);
// The segment's points (n of them, by arc length along it), on the piece's 2D curve or (placed) on its 3D placement.
std::vector<ON_3dPoint> segmentPoints(const Document& doc, const Object& piece, const PatternSegment& s, int n, bool placed);
double segmentLength(const Object& piece, const PatternSegment& s);
// The point at fraction `f` (0..1) of the segment's length.
ON_3dPoint segmentPointAt(const Document& doc, const Object& piece, const PatternSegment& s, double f, bool placed);
// The 2D -> 3D map: the piece's frame to its placement frame (identity when it has none).
ON_Xform placementXform(const Document& doc, const Object& piece);
// The grain line's angle (degrees, from the piece frame's x axis): its own, else along the piece's long side.
double grainDegrees(const Object& piece);

// Arc-length alignment: `n` pairs (A's point at fraction s, the chain's point at the same fraction of its length, or 1-s
// when reversed), 2D or placed in 3D. `bIndex`: which B segment the point fell on.
struct SeamPair {
    double s = 0;
    ON_3dPoint a, b;
    int bIndex = 0;
};
std::vector<SeamPair> seamPairs(const Document& doc, const PatternSeam& seam, int n, bool placed);
struct SeamCheck {
    double lengthA = 0, lengthB = 0;  // B: the chain's
    double difference = 0;            // |A - B|
    bool mismatch = false;            // more than kSeamMismatch of the longer (and more than the tolerance)
    bool broken = false;              // a side's piece or segment is gone
    std::string words;                // "A 230 mm, B 115 + 115 = 230 mm" / "differs by 12.5 mm (5.4%)"
};
SeamCheck checkSeam(const Document& doc, const PatternSeam& seam);

// ---- changes (each inside the open undo step, or one of its own) ------------------------------------------------------

// The curve marked as a piece named `name` (empty: "Piece1" ...; a name in use gets "2", "3" ...), moved to the 版片
// layer, its segments found and its placement proxy made where it lies. False with `why`.
bool makePiece(Document& doc, ObjectId id, const std::string& name, std::string* why = nullptr, std::string* given = nullptr);
// A split point added where the curve passes nearest `at` (world); the new segment's full name in `made`.
bool splitSegment(Document& doc, ObjectId piece, const ON_3dPoint& at, std::string* why = nullptr, std::string* made = nullptr);
bool renameSegment(Document& doc, ObjectId piece, int segment, const std::string& name, std::string* why = nullptr);
bool renamePiece(Document& doc, ObjectId piece, const std::string& name, std::string* why = nullptr);
// The segment of the piece under `at` (world, on the 2D curve or on its proxy); 0 when none.
int segmentAt(const Document& doc, const Object& piece, const ON_3dPoint& at, bool* onProxy = nullptr);
struct SeamOptions {
    bool reversed = false;
    double strength = 1;
    std::string kind = "plain";
    std::string name;  // empty: the next "seamN"
};
bool addSeam(Document& doc, const SeamSide& a, const std::vector<SeamSide>& b, const SeamOptions& o, std::string* why = nullptr,
             std::string* name = nullptr);
struct SeamEdit {
    std::optional<bool> reversed;
    std::optional<double> strength;
    std::optional<std::string> kind;
    bool remove = false;
};
bool editSeam(Document& doc, const std::string& name, const SeamEdit& e, std::string* why = nullptr);
// A piece's properties changed (name kept apart: renamePiece).
bool setPieceProperties(Document& doc, ObjectId piece, const std::function<void(PatternPiece&)>& change, std::string* why = nullptr);
bool addPin(Document& doc, ObjectId piece, const ON_3dPoint& target, std::string* why = nullptr, std::string* name = nullptr);
// The pieces placed front, back, left and right of the object's box (taking turns; a fifth goes a ring further out),
// standing upright, facing out, `gap` from the box. `around` 0: round the origin.
bool arrangeAround(Document& doc, const std::vector<ObjectId>& pieces, ObjectId around, double gap, std::string* why = nullptr,
                   std::string* said = nullptr);
// Move a piece's placement so it maps by `m` (from the piece's 2D frame).
bool setPlacement(Document& doc, ObjectId piece, const ON_Xform& m, std::string* why = nullptr);
// Card 63D: the piece's middle placed at `at`, its front facing `normal`, its 2D up (+y) along `up` (made square to
// the normal; when nearly parallel to it, the world's Y or Z is used). Flat, facing up: normal (0,0,1), up (0,1,0).
bool placePiece(Document& doc, ObjectId piece, const ON_3dPoint& at, ON_3dVector normal, ON_3dVector up, std::string* why = nullptr,
                std::string* said = nullptr);

ClothParams clothParams(const Document& doc);
void setClothParams(Document& doc, const ClothParams& p, const std::string& step = "Cloth");

// ---- WEINKLE --------------------------------------------------------------------------------------------------------

bool looksLikeWeinkle(const std::string& text);
struct WeinkleImport {
    int pieces = 0, seams = 0, pins = 0, supports = 0;
    std::vector<ObjectId> ids;  // the pieces' curves and their proxies
    std::vector<std::string> notMapped;  // what the file has that is not taken (said)
    std::string report;
};
// The project read into the document: pieces (curves and placements), seams, pins, supports and parameters. False with
// `report` saying why.
bool importWeinkle(Document& doc, const std::string& text, WeinkleImport& out);

// ---- words and the view ------------------------------------------------------------------------------------------------

// MCP's cloth op=list and get_object's "pattern".
Info patternInfo(const Document& doc);
Info pieceInfo(const Document& doc, const Object& piece);
Info seamInfo(const Document& doc, const SeamAt& s);
std::string patternWords(const Document& doc);

// What the pattern view and the 3D view draw over the model (2D: on the pieces; 3D: on their proxies): segment colours,
// seams in one colour on both sides (yellow when the lengths differ), the direction marks, names.
struct PatternOverlay {
    struct Line {
        std::vector<ON_3dPoint> points;
        ON_Color color;
        float width = 2;
        bool dashed = false;
    };
    struct Label {
        ON_3dPoint at;
        std::string text;
        ON_Color color;
    };
    struct Arrow {
        ON_3dPoint at;
        ON_3dVector dir;
        ON_Color color;
    };
    std::vector<Line> lines;
    std::vector<Label> labels;
    std::vector<Arrow> arrows;
};
// side: 0 both, 1 the 2D pieces only (the pattern view), 2 the 3D placements only.
PatternOverlay patternOverlay(const Document& doc, int side);
ON_Color segmentColor(int index);
ON_Color seamColor(int index);
inline const ON_Color kMismatchColor = ON_Color(240, 200, 0);
// The pattern view (side 1) shows only the 版片 layer; the 3D view beside it (side 2) all but it.
std::optional<Document::LayerOverride> patternLayerOverride(const Document& doc, int side);
// That override held while a viewport of that side draws or picks (side 0: nothing).
struct PatternDrawScope {
    const Document& doc;
    bool on = false;
    PatternDrawScope(const Document& d, int side);
    ~PatternDrawScope();
    PatternDrawScope(const PatternDrawScope&) = delete;
    PatternDrawScope& operator=(const PatternDrawScope&) = delete;
};

// ---- the 3dm file ----------------------------------------------------------------------------------------------------

void patternToAttributes(const Object& o, ON_3dmObjectAttributes& attrs);
void patternFromAttributes(Document& doc, ObjectId id, const ON_3dmObjectAttributes& attrs);

}  // namespace dn

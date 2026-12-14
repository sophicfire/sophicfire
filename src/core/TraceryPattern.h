// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47D (docs/commands/tracery.md section 15): a tracery pattern in a document, in three stages kept as one spec:
//   1. field: a cell (a tracery graph, 47A/47C) repeated by a symmetry (core/TraceryField.h): rotation, wallpaper, roll
//      (a strip rolled into a ring by the log-polar map) or unroll (a ring unrolled into a strip);
//   2. cut: by a closed curve, Cut / Frame / Whole / Fade;
//   3. map: onto a surface by its parameters (Fit: the cut pattern's extent over the whole surface; Ring: round a closed
//      surface, a whole number of copies round with the seam closing).
// The cut and any bending are done in the plane first, so the field's centre lines stay exact arcs and lines there;
// what a map bends (log-polar, a surface) is fitted within the tolerance and no longer rule geometry (said so).
//
// Outputs: the centre lines (Tracery::Skeleton), the bars (Tracery::Bars: flat, or a solid with Depth) and, mapped, their
// images on the surface (Tracery::Mapped: curves and the bars as trimmed surface, for 47E to thicken). The bars object
// carries the spec. At the end of every undo step the patterns whose inputs changed (the cell's graph, the boundary
// curve, the surface, the spec) are made again in place, inside that step: editing a cell's root is one undo step for
// the cell and every field made from it.

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/TraceryField.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::json {
struct Value;
}

namespace dn::tracery {

inline constexpr const char* kPatternKey = "DNURBS.TraceryPattern";          // "<pattern>|<part>": bars, s#i, mbars, ms#i
inline constexpr const char* kPatternSpecKey = "DNURBS.TraceryPattern.spec";  // on the bars: the spec (JSON)
inline constexpr const char* kPatternSigKey = "DNURBS.TraceryPattern.sig";    // on the bars: what it was made from

struct PatternSpec {
    std::string cell;              // the cell: a tracery graph's name
    FieldSpec field;
    double bar = 0;                // bar width (0: the cell's, its root w)
    int layers = 0;                // moulding layers (0: the cell's)
    double depth = 0;              // extruded (planar results; 0: flat)
    bool skeleton = true;          // the centre lines as curves too
    ON_Plane plane = ON_xy_plane;  // where the field lies (its origin: the field's centre / lattice corner)
    CutSpec cut;
    ObjectId boundary = 0;         // the closed curve it is cut by
    std::string map = "none";      // none, fit, ring
    ObjectId surface = 0;          // a surface or polysurface
    int face = 0;                  // its face
    int periods = 0;               // ring: copies round (0: as near the cell's own size as a whole number allows)
    bool rims = true;              // ring: a bar along each edge of the band
    bool swap = false;             // fit: the pattern's x along the surface's v
    bool flip = false;             // the pattern's x runs the other way round the surface
};
const std::vector<std::string>& mapModeNames();  // none, fit, ring

json::Value patternJson(const PatternSpec& s);
// From JSON: nested ({cell, field: {...}, cut: {...}, map: {...}, bar ...}) or flat ({symmetry, group, mode, surface ...}),
// over `base`. Nothing with `why` for unknown words.
std::optional<PatternSpec> patternFromJson(const json::Value& v, const PatternSpec& base, std::string* why);
std::vector<std::string> checkPattern(const PatternSpec& s);

// What a pattern takes from the document.
struct PatternInputs {
    std::vector<ProductCurve> cell;  // the cell's centre lines, in its graph's plane coordinates
    double cellBar = 6;
    int cellLayers = 1;
    std::optional<Boundary> boundary;
    std::shared_ptr<const ON_Surface> surface;
};

struct PatternResult {
    std::vector<std::unique_ptr<ON_Curve>> skeleton;  // in the plane (exact, unless rolled or unrolled)
    std::unique_ptr<ON_Brep> bars;
    std::vector<std::unique_ptr<ON_Curve>> mappedSkeleton;  // on the surface
    std::unique_ptr<ON_Brep> mappedBars;
    int copies = 0, curves = 0, openings = 0, pieces = 0, units = 0, keptUnits = -1, dropped = 0, periods = 0;
    bool exact = true;     // the plane results are exact arcs and lines
    double seamGap = -1;   // ring: the most the band's seam ends lie apart on the surface
    double bar = 0;
    int layers = 1;
    std::string why, summary;
    // Card 47E (core/TracerySolid.h): what a solid grows from. The cut field in the plane (the field's own coordinates:
    // centre lines and each one's half width; Cut: the flush faces) and, mapped, the map from the plane (x, y, z: z along
    // the surface's normal) and the x of the lines a ring band is cut along a period at a time (0, dx ... L). Empty for
    // rolled and unrolled fields.
    std::vector<ProductCurve> solidSkeleton;
    std::vector<double> solidHalfWidths;
    std::vector<RegionFace> solidFaces;
    bool solidFlush = false;
    std::function<ON_3dPoint(const ON_3dPoint&)> solidMorph;
    std::vector<double> solidCuts;
    double solidScale = 1;
    bool ok() const { return why.empty() && bars != nullptr; }
};
PatternResult buildPattern(const PatternSpec& s, const PatternInputs& in, double tol);

// ---- in a document
std::vector<std::string> patternNames(const Document& doc);
std::string nextPatternName(const Document& doc);  // Field1, Field2 ...
std::optional<PatternSpec> loadPattern(const Document& doc, const std::string& name);
ObjectId patternBars(const Document& doc, const std::string& name);
std::vector<std::pair<ObjectId, std::string>> patternObjects(const Document& doc, const std::string& name);
std::optional<PatternInputs> patternInputs(const Document& doc, const PatternSpec& s, std::string& why);
// The first face of a surface object that closes round (for Ring), or -1.
int roundFace(const Document& doc, ObjectId id);
std::string patternSignature(const Document& doc, const PatternSpec& s);

struct PatternApplied {
    bool ok = false;
    ObjectId bars = 0, mappedBars = 0;
    std::vector<ObjectId> objects;
    std::string summary;
    PatternResult result;
};
// Made (or made again) from the spec, its objects replaced in place, in one undo step `step` (or the open one). When it
// cannot be made the objects there stay as they were.
PatternApplied applyPattern(Document& doc, const std::string& name, const PatternSpec& s, const std::string& step);
bool deletePattern(Document& doc, const std::string& name, const std::string& step);
// What the step end hook does: every pattern whose inputs changed made again (lines said, one per pattern).
std::vector<std::string> followPatterns(Document& doc);

// ---- examples, each made whole (its cell as a design beside it, its boundary curve or cylinder, the pattern):
//   carlisle  a translational panel of cusped quatrefoils in squares, cut by a rectangle through the outer cells, framed;
//   rosefade  rotating-petal roses in rings round a centre, cut by a circle, the bars fading towards it;
//   rolled    a strip of quatrefoil squares rolled into a ring by the log-polar map, two rows growing outwards;
//   ringband  a band of quatrefoil squares round a cylinder, whole copies round, the seam closing.
std::vector<std::string> patternExampleNames();
std::string patternExampleNote(const std::string& name);
// The pattern's name (empty with `why`); one undo step `step` (or the open one).
std::string makePatternExample(Document& doc, const std::string& name, const ON_3dPoint& at, const std::string& step, std::string& why,
                               PatternApplied* applied = nullptr);

// run_code's dn.tracery.field / cut / map / pattern / patterns (op, the pattern's name, the JSON given): the answer.
json::Value patternCall(Document& doc, const std::string& op, const std::string& name, const json::Value& data, std::string& why);

}  // namespace dn::tracery

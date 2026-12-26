// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47E (docs/commands/batch47_tracery.md, docs/commands/tracery.md section 16): tracery grown into solids. One
// skeleton (a design's centre lines, or a pattern's cut field with each piece's own half width), three ways:
//   - steps: the bars offset at w/2, w/2 - a, w/2 - 2a ... (every centre line by its own half width less k·a, the
//     arrangement trimmed again for each ring), each ring standing on the one below to its own height: the widest
//     lowest, the core tallest; exact arcs and lines, planar and ruled faces, one closed polysurface;
//   - sweep: a section (flat, bevel, round, torus, groove, ridge, or a 48A moulding profile turned on its side) swept
//     along each centre line (a revolve round an arc's centre, an extrusion along a line), flat at its ends so a bar
//     running into another is buried in it; at an outside corner (more than 180 degrees between the bars) each bar runs
//     on to the corner's bisector (a mitre), at a free end it turns round (a round end); all of it made one by a Boolean
//     union, so three-way junctions and cusps meet along the true intersection curves;
//   - sdf: the height is a function of the distance to the skeleton, each piece by its own half width (a round wire, a
//     dome on a flat back, a ridge), the pieces joined by a smooth minimum so junctions blend; meshed as an SDF object
//     (the SDF tools take it on: SDFToNURBS, SDFToMesh), or a plain mesh, or NURBS.
// A band mapped round a surface (47D's Ring, or Fit) is grown in the plane a period at a time and bent onto the surface
// with the height along its normal, then joined into one closed polysurface (steps).
//
// Manufacturing checks read the plane regions and the solid: for jewellery the narrowest wire, the smallest hole, sharp
// cusp points, whether it is one piece, its volume and weight in a metal; for a pattern panel the narrowest rib, the
// smallest cut gap, inside corners a cutter cannot reach, the open-area ratio; and the outlines as 2D cut lines (DXF or
// SVG, exact arcs and lines).

#include <functional>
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

// What a solid grows from: centre lines in a plane with a half width each.
struct SolidSource {
    std::string kind;  // design, pattern
    std::string name;
    ON_Plane plane = ON_xy_plane;
    std::vector<ProductCurve> skeleton;
    std::vector<double> halfWidths;  // one per centre line
    int layers = 1;                  // the source's own moulding layers
    bool flush = false;              // Cut: the bars are `faces`, cut flush at the boundary
    std::vector<RegionFace> faces;   // Cut's faces
    // mapped onto a surface: plane (x, y, z) of the field to the model (z along the surface's normal); `cuts` the x of
    // the lines the band is cut along a period at a time (Ring: 0, dx ... L, and only (0, L) is kept)
    std::function<ON_3dPoint(const ON_3dPoint&)> morph;
    std::vector<double> cuts;
    double scale = 1;  // mapped: model lengths per plane length (about; Ring keeps the cells' shape)
    std::string mapped; // "", ring, fit
    std::string why;
    bool ok() const { return why.empty() && !skeleton.empty(); }
    double barWidth() const;  // the widest bar
};

struct SolidSpec {
    std::string method = "steps";  // steps, sweep, sdf
    double height = 0;             // the top above the plane (0: the bar width); a mapped band: its thickness
    bool inward = false;           // mapped: grown against the surface's normal
    // steps
    int steps = 0;                 // rings (0: the source's layers, at least 2)
    double stepWidth = 0;          // how far each ring is set in (0: half the narrowest bar over the steps)
    bool stepOuter = true;         // the outer edge stepped too (No: straight up)
    // sweep
    std::string section = "round"; // flat, bevel, round, torus, groove, ridge, or moulding:<profile or stack>
    // card 47G: outline (default): the section runs round every opening's outline and the outer edge, mitred at the
    // corners, the top the region moved in by its width (one exact polysurface, no Booleans); centre: 47E's sweep along
    // the centre lines fused by OCCT
    std::string path = "outline";
    double sectionWidth = 0;       // outline: how far in from the edge the section reaches (0: just under half the narrowest bar)
    // sdf
    std::string profile = "dome";  // dome (flat back), round (a whole wire both sides of the plane), ridge
    double blend = 0;              // the smooth radius at junctions (0: half the narrowest half width)
    int resolution = 0;            // grid cells across the longest side (0: by the bar, 96 to 360)
    std::string output = "sdf";    // sdf (an SDF object), mesh, nurbs
};
const std::vector<std::string>& solidMethodNames();   // steps, sweep, sdf
const std::vector<std::string>& sectionNames();       // flat, bevel, round, torus, groove, ridge (and moulding:...)
const std::vector<std::string>& sdfProfileNames();    // dome, round, ridge
const std::vector<std::string>& sdfOutputNames();     // sdf, mesh, nurbs
const std::vector<std::string>& sweepPathNames();     // outline, centre (card 47G)
std::vector<std::string> checkSolid(const SolidSpec& s);

json::Value solidJson(const SolidSpec& s);
std::optional<SolidSpec> solidFromJson(const json::Value& v, const SolidSpec& base, std::string* why);

struct SolidResult {
    std::unique_ptr<ON_Brep> brep;  // steps, sweep, sdf as NURBS
    std::unique_ptr<ON_Mesh> mesh;  // sdf (an SDF object when output is sdf: the mesh carries the tree)
    bool exact = false;             // exact arcs and lines (steps and sweep in the plane)
    int pieces = 0;                 // separate solids
    int parts = 0;                  // steps: rings; sweep: swept pieces; sdf: centre lines
    double volume = 0;              // model units cubed
    double seconds = 0;
    bool closed = false;            // a closed solid (brep) / watertight (mesh)
    std::string why, summary;
    bool ok() const { return why.empty() && (brep || mesh); }
};
SolidResult growSolid(const SolidSource& src, const SolidSpec& spec, double tol);

// The section a sweep uses (lateral s from the centre line, height z up), as a closed curve in the plane's x (s) and
// y (z); half: only s >= 0 (closed along the axis). Null with `why`.
std::unique_ptr<ON_Curve> sweepSectionCurve(const std::string& section, double halfWidth, double height, bool half, std::string* why = nullptr);

// The signed distance of the SDF way at a point of the plane's coordinates (negative inside).
double tracerySdf(const SolidSource& src, const SolidSpec& spec, const ON_3dPoint& p);

// ---- manufacturing checks
struct CheckSpec {
    std::string use = "jewellery";  // jewellery, panel
    double minWire = 0;             // jewellery: the narrowest wire cast well (0: 0.4 mm in model units)
    double minHole = 0;             // jewellery: the smallest hole that stays open (0: 0.4 mm)
    std::string metal = "silver";   // jewellery: silver, gold18, gold14, gold22, platinum, palladium, brass, bronze, titanium, steel, wax
    double minRib = 0;              // panel: the narrowest rib (0: 3 mm)
    double tool = 0;                // panel: the cutter's diameter (0: 3 mm; laser: a small one)
    double unitsPerMm = 1;          // model units in a millimetre (set from the document)
};
const std::vector<std::string>& metalNames();
double metalDensity(const std::string& metal);  // g/cm³
struct CheckResult {
    double minWire = 0;       // narrowest bar (2 × the smallest half width), model units
    double minHole = 0;       // smallest opening (its inscribed circle's diameter)
    int holes = 0;            // openings
    int smallHoles = 0;       // openings under the limit
    int thinWires = 0;        // centre lines whose bar is under the limit
    int sharpCusps = 0;       // corners of openings sharper than 30 degrees (cast as sharp as the mould allows)
    int tightCorners = 0;     // panel: inside corners of openings sharper than the cutter can make (radius < tool / 2)
    int pieces = 0;           // separate pieces (the plane regions; the solid's when given)
    double barArea = 0, outerArea = 0, openRatio = 0;  // panel: open area over the whole outline
    double cutLength = 0;     // panel: the cut lines' length
    double volume = 0;        // the solid's, model units cubed
    double weight = 0;        // grams (jewellery)
    bool ok = true;
    std::vector<std::string> problems;
    std::string summary;      // in words
    // Where the problems are, in the model (the Tracery panel lists them and shows the one clicked; at most 200):
    // kind "wire" (a bar under the limit, at its centre line's middle), "hole" (an opening under the limit, at its
    // middle), "cusp" (a point sharper than 30 degrees, at the corner). `size`: the width or diameter measured.
    struct Mark {
        std::string kind;
        ON_3dPoint at;
        double size = 0;
        std::string text;
    };
    std::vector<Mark> marks;
};
// The checks of a source (and its solid when given).
CheckResult checkSource(const SolidSource& src, const CheckSpec& spec, const ON_Geometry* solid);

// The outlines (outer edges and openings, layer 0) as 2D cut lines in the plane's coordinates: SVG (paths of exact
// arcs and lines, mm when unitsPerMm says so) and DXF (LINE and ARC entities, R12).
std::string cutLinesSvg(const SolidSource& src, double unitsPerMm = 1);
std::string cutLinesDxf(const SolidSource& src);

// The plane regions of a source (outer edges and openings of layer 0), for the checks and the cut lines; Cut's faces
// as they are.
std::vector<RegionFace> sourceFaces(const SolidSource& src);

// ---- in a document: a solid is an object on Tracery::Solid carrying its spec and its source's name; it is made
// again at the end of every undo step in which its source changed (a design's graph, a pattern's spec or inputs).
inline constexpr const char* kSolidKey = "DNURBS.TracerySolid";          // the solid's name
inline constexpr const char* kSolidSpecKey = "DNURBS.TracerySolid.spec";  // its spec and source (JSON)
inline constexpr const char* kSolidSigKey = "DNURBS.TracerySolid.sig";    // what it was made from

// A design's or pattern's source by name (a design first, then a pattern); `why` when there is none.
SolidSource solidSource(const Document& doc, const std::string& name);
std::vector<std::string> solidNames(const Document& doc);
std::string nextSolidName(const Document& doc);  // Solid1, Solid2 ...
ObjectId solidObject(const Document& doc, const std::string& name);
struct SolidApplied {
    bool ok = false;
    ObjectId id = 0;
    std::string summary;
    SolidResult result;
    SolidSource source;
};
// Made (or made again) in one undo step `step` (or the open one); the object stays as it was when it cannot be made.
SolidApplied applySolid(Document& doc, const std::string& name, const std::string& sourceName, const SolidSpec& s, const std::string& step);
bool deleteSolid(Document& doc, const std::string& name, const std::string& step);
std::optional<std::pair<std::string, SolidSpec>> loadSolid(const Document& doc, const std::string& name);  // source, spec
std::vector<std::string> followSolids(Document& doc);

// ---- examples: ring (a quatrefoil band round a cylinder of 18 mm, thickened in steps), pendant (a rose of rotating
// petals cut by a circle with a frame, grown as an SDF dome), panel (a translational panel fading towards its edge,
// stepped mouldings). Each made whole (cell, pattern, solid), one undo step. The solid's name.
std::vector<std::string> solidExampleNames();
std::string solidExampleNote(const std::string& name);
std::string makeSolidExample(Document& doc, const std::string& name, const ON_3dPoint& at, const std::string& step, std::string& why,
                             SolidApplied* applied = nullptr);

// run_code's dn.tracery.solid / solids / check / cutlines (op, name, the JSON given): the answer.
json::Value solidCall(Document& doc, const std::string& op, const std::string& name, const json::Value& data, std::string& why);

}  // namespace dn::tracery

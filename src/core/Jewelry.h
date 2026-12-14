// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Jewelry tools (docs/commands/jewelry.md, batch 18): ring sizes, ring shanks, faceted gems, gem seats (cutters), stone
// and metal weights, pavé, prongs and bezels. DNURBS's own: gem cuts are parametric models built from public standard
// proportions (no plugin's library, files or names are used).
//
// Everything here is in millimetres; the commands scale into the file's unit (mmToDoc) and say so when the file is not
// in millimetres.
//
// A gem is an ordinary closed polysurface of planar facets carrying DNURBS's own user data (GemData): its cut, size,
// proportions, stone and its frame (origin at the middle of the girdle, z out through the table). The frame turns and
// moves with the gem; Rhino reads the gem as a plain polysurface.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;

// ---------------------------------------------------------------- tables (data/jewelry/*.json)

// The text of a table: <settings>/jewelry/<name>.json when there is one (DNURBS_SETTINGS_DIR, else the user's
// Application Support/Sophicfire), otherwise the copy built in from data/jewelry/. name: "ring_sizes", "metals",
// "gem_materials".
std::string jewelryTableText(const std::string& name);
// Tests: read tables from this folder instead (empty: back to the usual places); cached tables are dropped.
void setJewelryTableFolder(const std::string& folder);

struct RingSizeEntry {
    std::string size;          // "7", "7.5", "N1/2"
    double diameter = 0;       // inside, mm
    double circumference = 0;  // inside, mm
};
struct RingSizeStandard {
    std::string id;    // "US", "EU", "UK", "JP", "HK", "CN"
    std::string name;  // "United States and Canada"
    std::string rule;  // how the sizes are made, in words
    std::vector<RingSizeEntry> sizes;
};
const std::vector<RingSizeStandard>& ringSizeStandards();
// By id (any case); null for none.
const RingSizeStandard* ringSizeStandard(const std::string& id);
// One size of a standard ("7", "7.50" and "7 1/2" find 7.5; any case for letters); nothing when it has no such size.
std::optional<RingSizeEntry> ringSize(const std::string& standard, const std::string& size);
// The size of the standard nearest this inside diameter.
std::optional<RingSizeEntry> nearestRingSize(const std::string& standard, double diameter);

struct Density {
    std::string id;    // "18KY", "Diamond"
    std::string name;  // "Gold 18K yellow" (the id again for stones)
    double density = 0;  // g/cm3
};
const std::vector<Density>& metalDensities();
const std::vector<Density>& gemMaterials();
// By id or name (any case, a unique start is enough); null for none.
const Density* findDensity(const std::vector<Density>& list, const std::string& text);

// ---------------------------------------------------------------- units

// The factor taking millimetres to the document's unit (1 in a millimetre file).
double mmToDoc(const Document& doc);
// A line to say before a jewelry command when the file is not in millimetres (empty when it is).
std::string jewelryUnitWarning(const Document& doc);

// ---------------------------------------------------------------- gems

enum class GemCut { Round, Princess, Oval, Pear, Marquise, Emerald, Cushion, Heart, Baguette, Trillion, Asscher, Radiant };
const std::vector<GemCut>& allGemCuts();
const char* gemCutName(GemCut c);
std::optional<GemCut> gemCutNamed(const std::string& text);  // any case, a unique start is enough

// A gem's size and proportions. width along the frame's x, length along its y (the same for round and square cuts);
// table, crown, girdle and pavilion as fractions of the width (crown, girdle, pavilion: heights).
struct GemSpec {
    GemCut cut = GemCut::Round;
    double width = 1, length = 1;
    double table = 0.56, crown = 0.16, girdle = 0.03, pavilion = 0.43;
    std::string material = "Diamond";
    bool operator==(const GemSpec&) const = default;
};
// The cut's standard proportions and length-to-width ratio, for this width (length 0: the cut's usual ratio).
GemSpec standardGem(GemCut cut, double width, double length = 0);
// Whether the cut keeps length = width (round, square and the like).
bool gemCutIsSquare(GemCut cut);
// "Round 5 x 5 mm, table 56%, crown 16%, girdle 3%, pavilion 43%, Diamond"
std::string gemSpecText(const GemSpec& s);
// The same words (or "Cut=Oval Width=6 Length=8 Table=0.6 ..." / "Size=5") read back over `base`; nothing (with `why`)
// for words it does not understand or sizes that cannot be.
std::optional<GemSpec> parseGemSpec(const std::string& text, const GemSpec& base, std::string* why = nullptr);

// The girdle's outline (counterclockwise in the frame's x, y; centred on the origin).
std::vector<ON_2dPoint> gemOutline(const GemSpec& s);
// Heights in the gem's frame: the girdle from -girdle/2 to +girdle/2, the table's top, the culet's bottom (mm).
double gemGirdleTop(const GemSpec& s);
double gemTableTop(const GemSpec& s);
double gemCuletBottom(const GemSpec& s);
// The gem's facets as a closed polysurface of planar faces, placed on `frame`, with its GemData. Null if it cannot be
// made. `scale`: model units per mm.
std::unique_ptr<ON_Brep> gemBrep(const GemSpec& s, const ON_Plane& frame, double scale = 1);
// Its volume (mm3, worked out from the facets) and weight in carats (by its material's density).
double gemVolume(const GemSpec& s);
double gemCarats(const GemSpec& s);

struct GemInfo {
    GemSpec spec;
    ON_Plane frame;     // origin mid girdle, z out through the table
    double scale = 1;   // model units per mm when it was made (scaled with the gem since)
};
// The gem a geometry is (its GemData); nothing for anything else.
std::optional<GemInfo> gemOf(const ON_Geometry& g);
void setGemData(ON_Geometry& g, const GemInfo& info);
// The gem made again with a new spec, in place (Properties); false with `why` when it cannot be.
bool changeGem(Document& doc, std::uint64_t id, const GemSpec& spec, std::string* why = nullptr);

// ---------------------------------------------------------------- rings

enum class ShankProfile { D, Flat, Round, Knife, Square, Curve };
const char* shankProfileName(ShankProfile p);
std::optional<ShankProfile> shankProfileNamed(const std::string& text);
struct ShankSpec {
    ShankProfile profile = ShankProfile::D;
    double width = 3, thickness = 1.8;           // at the bottom (mm): along the finger, and out from the inner circle
    double topWidth = 0, topThickness = 0;       // at the top (0: the same as the bottom)
};
// The section's outline in (out from the inner circle, along the finger) for this width and thickness: a closed curve
// from 0 to `thickness` out and -width/2 to width/2 along. `custom` (a closed planar curve) is fitted into that box for
// ShankProfile::Curve.
std::unique_ptr<ON_NurbsCurve> shankSection(ShankProfile p, double width, double thickness, const ON_Curve* custom = nullptr,
                                            const ON_Plane* customPlane = nullptr);
// The shank round the inner circle `inner` (its normal along the finger, its y axis up to the top of the ring), all in
// model units; null with `why` when it cannot be made.
std::unique_ptr<ON_Brep> ringShank(const ON_Circle& inner, const ShankSpec& spec, double scale, const ON_Curve* custom,
                                   const ON_Plane* customPlane, std::string& why);

// ---------------------------------------------------------------- placing gems

// A point on a surface, polysurface, mesh or SubD nearest `p`, with the outward normal there; false for other objects.
bool surfaceFrameAt(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& at, ON_3dVector& normal);
// The gem's frame standing on a surface point: z along the normal, x as near `along` as can be (unset: any), origin
// `depth` mm (times scale) below the point.
ON_Plane gemFrameAt(const ON_3dPoint& at, const ON_3dVector& normal, const ON_3dVector& along, double depthModel);

// GemsOnCurve's layout: where along the curve (arc lengths) the gems go and their widths (mm). count 0: as many as fit.
// Closed curves are filled all round. Empty when not even one fits.
struct CurveLayout {
    std::vector<double> at;     // arc length of each gem's middle (model units)
    std::vector<double> sizes;  // each gem's width (mm)
};
CurveLayout layoutOnCurve(double length, bool closed, double sizeFrom, double sizeTo, double gap, int count, double scale);

// ---------------------------------------------------------------- seats

// GemCutter: what to cut from the metal for a gem: the girdle's outline grown by `clearance` from above the table down
// to the girdle, a seat following the pavilion (grown by clearance) down to a through hole of `holeRatio` of the girdle,
// and the hole `throughDepth` below the culet. Round gems give a solid of revolution, the others planar faces.
struct CutterSpec {
    double clearance = 0.05;    // mm
    double above = 1.0;         // mm above the table top
    double holeRatio = 0.5;     // of the girdle's size
    double throughDepth = 3.0;  // mm below the culet
};
std::unique_ptr<ON_Brep> gemCutter(const GemInfo& gem, const CutterSpec& spec);

// ---------------------------------------------------------------- weights

// The volume a closed solid (brep, extrusion, closed mesh) encloses, in mm3 of a document in `doc`'s unit; false when
// it has none.
bool solidVolumeMm3(const Document& doc, const ON_Geometry& g, double& mm3);

// GemReport: the gems counted by cut, size and stone, with their weight in carats (by each stone's density, or
// `density` g/cm3 for all when above 0), largest first.
struct GemReportRow {
    GemCut cut = GemCut::Round;
    double width = 0, length = 0;  // mm
    std::string material;
    int count = 0;
    double caratsEach = 0, caratsTotal = 0;
};
std::vector<GemReportRow> gemReport(const std::vector<GemSpec>& gems, double density = 0);
// "Round 2 x 2 mm  x 13  Diamond  0.031 ct each  0.403 ct" lines with a total; the same as CSV (a header line first).
std::string gemReportText(const std::vector<GemReportRow>& rows);
std::string gemReportCsv(const std::vector<GemReportRow>& rows);

// ---------------------------------------------------------------- polyhedra

// A closed polysurface of planar faces from corners and faces (each a loop of corner indices, counterclockwise seen
// from outside). Neighbouring faces share their edges. Null if a face is not planar or the result is not closed.
std::unique_ptr<ON_Brep> polyhedronBrep(const std::vector<ON_3dPoint>& points, const std::vector<std::vector<int>>& faces,
                                        double tol);

}  // namespace dn

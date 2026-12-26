// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 31B (docs/commands/ai_native_plan_check.md): MCP's `check` tool. Checks on objects (or the whole model), each
// answered with pass / fail and its numbers, so an AI client can check its result before handing it in instead of
// measuring it by hand or looking at pictures. Read only. Built on what the analysis commands already have: Check
// (valid), get_object's numbers (closed, area, volume, box: the same values), ClosestPt's object mode (distance),
// Clash and the boolean intersection (interference), ThicknessAnalysis's rays (walls) and IntersectSelf.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ArchSemantics.h"  // card 35C: building requirements
#include "core/BaseSurface.h"    // card BASE-B: base_surface's limits
#include "core/Likeness.h"       // card LIKE: likeness's request
#include "core/ObjectInfo.h"
#include "core/StyleFit.h"  // card 67A: vehicleFits

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// One dimension requirement: the same shape as a plan step's `expect` (card 31A). Every field given is compared with
// get_object's value; fields left out are not checked.
struct Expect {
    std::optional<ObjectId> id;           // which object; unset: each object checked
    std::optional<std::string> kind;      // "Brep", "Mesh", "SubD", "NurbsCurve" ... (get_object's kind)
    std::optional<bool> closed, valid;
    std::optional<ON_3dVector> size;      // the box's x, y, z sizes
    std::optional<ON_3dPoint> min, max, centre;
    std::optional<double> volume, area, length, radius;
    std::optional<int> faces, edges;
    std::optional<double> tol;            // lengths (size, min, max, centre, length, radius); default: the model's tolerance x 10
    std::optional<double> relTol;         // volume and area, as a share (default 0.001: 0.1 %)
    std::vector<std::string> ignored;     // fields given that check does not compare (a plan step's "new" ...), told back
};

struct SymmetryPlane {
    // "x", "y" or "z": the plane across that axis (x: the YZ plane), through the objects' box centre; or origin + normal.
    std::string axis;
    std::optional<ON_3dPoint> origin;
    std::optional<ON_3dVector> normal;
};

// Card 59E-2 (ModelCheckCurved.cpp): check curved's limits (each left out: its default).
struct CurvedLimits {
    std::optional<double> minRadius;      // the tightest radius allowed (default min_radius, else 1 m)
    std::optional<int> maxInflections;    // in one section (default max_inflections, else 2)
    std::optional<double> panel;          // panel size (1.5 m)
    std::optional<double> bendLimit;      // % of a panel's diagonal its corners may be off a plane, cold-bent (1.5)
    std::optional<double> maxFolded;      // share of the panels that may need a fold (0)
    std::optional<double> minHeadroom;    // clear height under which a floor's part is low (2.2 m)
    std::optional<double> maxLow;         // share of the floor area that may be low (0.1)
    std::optional<double> storeyHeight;   // floors every this on a mass with no building yet (3.5 m)
    std::optional<double> maxSlope;       // a walkable roof's slope, rise over run (1/12)
    std::optional<bool> walkable;         // a walkable sloped roof is required
};

struct CheckRequest {
    std::vector<ObjectId> ids;        // empty: every object shown in the model
    std::vector<std::string> checks;  // valid, closed, volume, area, box, clearance, wall, expect, printable, symmetry; empty: by what is given
    std::vector<ObjectId> against;    // clearance: the second group (empty: the pairs within ids)
    std::optional<double> clearance;  // the gap required between the groups (at least this)
    std::optional<double> minWall;    // wall and printable: the thinnest wall allowed
    std::vector<Expect> expect;
    std::optional<SymmetryPlane> symmetry;
    std::optional<double> tol;        // symmetry's allowed deviation, clearance's slack; default: the model's tolerance x 10
    // Batch 34A (docs/commands/ai_freeform.md): surface quality.
    std::optional<std::string> level;        // continuity, reflection: every seam at least "G0", "G1" or "G2"
    std::optional<double> angleTol;          // G1: degrees (default 2, as list_edges' tangent)
    std::optional<double> curvatureTol;      // G2: the curvature across a seam within this share (default 0.05)
    std::optional<ON_3dVector> direction;    // draft: the pull (default +Z); reflection: the view (default head-on)
    std::optional<double> minDraft;          // draft: degrees required
    std::optional<double> minRadius;         // curvature: the smallest radius of curvature allowed
    std::optional<int> maxInflections;       // fairness: at most this many inflections in any one section (card 37E)
    std::optional<int> maxInflectionsTotal;  // fairness: at most this many over all its sections (card 37E)
    std::optional<double> maxDeviation;      // deviation: at most this far apart
    // Card 39Z: deviation with the ids taken together as one shape (a frame and its seat against one reference mesh),
    // compared with `against` taken together; else each id against each.
    bool together = false;
    // Card FIT-C (docs/commands/fit_to_reference.md): deviation for fitting (core/FitDeviation.h), used when any is given:
    // way "to" (the ids to against: ours to the reference), "from" (against to the ids) or "both"; a half model (only the
    // side of a world plane where the ids lie: "y" through 0, or axis + place); regions (each a box, our SubD faces, or
    // some of the ids); mean, p95 and max each. The ids are taken together, against together.
    std::string fitWay;
    int halfAxis = -1;
    double halfAt = 0;
    int halfSide = 0;
    struct Region {
        std::string name;
        std::optional<ON_BoundingBox> box;
        std::vector<int> faces;
        std::vector<ObjectId> ids;
    };
    std::vector<Region> regions;
    // Card SCULPT-AI-D (docs/commands/sculpt_ai.md): checks=["volume_diff"]: the ids against `against` (or the model's
    // references) by volume on a grid of cells; the cells' size (left out: the shapes' longest side / 96).
    std::optional<double> cell;
    // Card 35C (docs/commands/arch_objects_semantics.md): the building's requirements (checks=["building"]).
    std::optional<arch::BuildingRequirements> building;
    // Card 59E-2: checks=["curved"]'s limits.
    std::optional<CurvedLimits> curved;
    // Card BASE-B (docs/commands/base_surface.md): checks=["base_surface"]'s limits (loops, openings allowed, budget ...).
    std::optional<BaseSurfaceLimits> baseSurface;
    // Card 61A: checks=["style_fit"]: the style (a name or JSON) whose recognition criteria are measured on each object;
    // its kind ("form", "arch"; empty: whichever library has it, form languages first) and a mix laid over it.
    std::optional<std::string> style;
    std::string styleKind, styleMix;
    // Card 66E: checks=["jewelry_ready"]'s way of making it (data/jewelry/production.json: casting, resin_print,
    // metal_print; empty: the table's default).
    std::string process;
    // Card 35L-D (docs/commands/ai_modeling_logic.md, the eval's image tasks; control channel only, not the MCP tool):
    // deviation between the objects taken together and these points (an original model's samples, placed by the judge),
    // both ways; and `samplePoints` points spread evenly (by area) over the objects' display meshes, answered as a list.
    std::vector<ON_3dPoint> referencePoints;
    int samplePoints = 0;
    // Card LIKE (docs/commands/likeness.md): checks=["likeness"]: the ids against `against` (or the reference objects,
    // or the images in it) by silhouettes per view, landmarks, lines and turns. likenessOut, when set, gets the whole
    // measuring (the window draws the overlay pictures from it).
    std::optional<LikenessRequest> likeness;
    std::shared_ptr<LikenessResult> likenessOut;
};

// Every check asked for: {"pass": all passed, "failed": [one line each], "units", "results": [one map a check and object
// or pair]}; {"error": why} when the request cannot be answered (an unknown check, no such object ...).
Info runChecks(const Document& doc, const CheckRequest& req);

// Batch 34A: one row of a check (ModelCheckSurface.cpp makes the surface-quality ones).
struct CheckRow {
    Info row;
    bool pass = false;
    std::string failLine;
};
// continuity, curvature, fairness, reflection and draft on `objs` (and between them and `others`) for those of them in
// `want`. `error` set when the request cannot be answered.
std::vector<CheckRow> surfaceQualityChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs,
                                           const std::vector<const Object*>& others, const std::vector<std::string>& want,
                                           std::string& error);

// Card 59E-2 (ModelCheckCurved.cpp): checks=["curved"]: fairness, min_radius, panels, headroom and walkable_roof on
// each mass in `objs` (a building's piece: its masses; none given: every mass in the model, the built-on ones too).
std::vector<CheckRow> curvedChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs, std::string& error);

// Card BASE-B (ModelCheckBase.cpp): checks=["base_surface"]: each SubD (or mesh cage) in `objs` as a base surface: openings,
// feature lines end to end, loops through, fair structure lines, spacing, poles, budget, symmetry, and against a
// reference (req.against) its proportions and deviation. One row an item, each with a level (pass, warn, fail).
// Card LIKE (ModelCheckLikeness.cpp): checks=["likeness"]: one row a view's silhouette, the landmarks, each line, the turns,
// and a summary row naming the biggest differences first.
std::vector<CheckRow> likenessChecks(const Document& doc, const CheckRequest& req, std::string& error);

std::vector<CheckRow> baseSurfaceChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs, std::string& error);

// Card 66E (ModelCheckJewelry.cpp): checks=["jewelry_ready"]: the objects taken as one jewelry piece (core/JewelryReady.h),
// one row a finding (wall, prong, stone_gap, grip, inside_edge, connected, overhang, sprues, weight ...).
std::vector<CheckRow> jewelryReadyChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs, std::string& error);

// Card 67A (ModelCheckVehicle.cpp): checks=["vehicle_package"]: each vehicle package among `objs` (the parts Vehicle made)
// read back as it is now and checked (core/Vehicle.h check: people fit, steering inside the arches, ground clearance,
// approach and departure angles; wing and tail ratios; beam and freeboard), one row an item. And style_fit kind=vehicle:
// a category's criteria on each package.
// Card 67B: with `surface`, checks=["vehicle_surface"] instead: the body surfaces (Vehicle.h checkSurface: closed and
// light, G2 across the centre plane, the highlight lines' breaks and wobbles by where they are, the zebra numbers, the
// wheels seen through their arches).
// Card 67F: `which` 2: checks=["vehicle_anatomy"]: a car's anatomy (VehicleAnatomy.h checkAnatomy: the pillars there
// and in their ranges, the windscreen's rake, the wipers on the cowl, the mirrors at the A-pillar's foot, the handles
// on the shoulder line in a door, the door cuts at the pillars, the grille between the lamps, the lamps in the corners,
// no fitting floating or sunk).
std::vector<CheckRow> vehicleChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs, std::string& error,
                                    int which = 0);
std::vector<std::pair<ObjectId, dn::form::FitResult>> vehicleFits(const Document& doc, const std::vector<const Object*>& objs, const dn::json::Value& style);

// Batch 35: the summary lines of one surface check (continuity, fairness ...) on `ids` (and between them and
// `others`), each "check continuity: ..." as the check tool says it, for an intent's answer.
std::vector<std::string> qualityLines(const Document& doc, const std::vector<ObjectId>& ids, const std::vector<ObjectId>& others,
                                      const std::string& check, const std::optional<std::string>& level = std::nullopt);

// The checks known, for error messages and describe_tool.
const std::vector<std::string>& checkNames();

// Card 31A can share this: how one object's get_object details (objectDetails) meet an expect. {"pass", "items": [{"field",
// "want", "got", "pass"}], "ignored"}.
Info compareExpect(const Info& details, const Expect& e, double defaultTol);

// The thinnest wall of a closed object, from ThicknessAnalysis's rays: each point of its finer mesh measured along the
// surface's normal into the object to the far side. `samples` points about `spacing` apart; each within `meshDeviation`
// of the true surface.
struct WallResult {
    bool measured = false;
    std::string why;  // when not measured
    double thinnest = 0;
    ON_3dPoint at, across;  // the thinnest sample and where its ray leaves the object
    size_t samples = 0;
    double spacing = 0, meshDeviation = 0;
    double thinShare = 0;  // the share of the surface thinner than the limit given
    double thickest = 0, mean = 0;  // card 34C: the thickest sample and the area-weighted mean (an even wall: close to thinnest)
};
WallResult thinnestWall(const std::shared_ptr<const ON_Geometry>& g, double thinBelow);

// Places where a mesh's faces pass through each other (not neighbours meeting along their shared edges and corners): a
// point on each crossing found, at most `cap`. `checked` false when the mesh is too big to check (over 300 000 faces).
std::vector<ON_3dPoint> meshSelfIntersections(const ON_Mesh& m, double tol, size_t cap, bool* checked = nullptr);

}  // namespace dn

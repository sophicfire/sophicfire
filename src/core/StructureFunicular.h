// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52B (docs/commands/structure.md section 4, docs/commands/batch52_structure.md "52B"): how far a form is from a
// compression-only form on the same supports. Concept only, to be confirmed by a structural engineer.
//
// The form is meshed in even triangles (about `nodes` points). On 52A's supports the hanging net is found with force
// densities (the linear form of a net of springs of zero rest length: each free point in balance between its edges'
// pulls and its load), its points kept over their places in plan and only their heights found; the loads are the
// net's own weight (each point a third of the area of its triangles, made again from the net found each round), the
// net turned upside down (pushed up instead of hanging) and scaled so its top is the form's top. The edges' force
// densities are the cotangent weights of the triangles seen almost in plan (heights scaled by kLift), so a net of
// uneven triangles still gives the same surface, and a vertical wall (which no compression net stands on) ties its top
// to its foot.
//
// Saddles (mostly negative Gaussian curvature, with free edges) are compared with a tension net instead: every edge
// point held where it is, no load, a prestress of equal force densities: the surface in balance in tension alone.
//
// The deviation at each point of the form is its distance to the found surface (signed: + where the form lies above
// it), as a share of the rise; it is drawn in bands of one colour (light where the form follows, deep where it does
// not), the zones above 5 % are outlined and the largest few marked. Its 90th percentile (by area) gives the reading
// (small / medium / large) and, as 0..1, 52A's Request::deviation, which reorders the candidates. The form is never
// changed: the blend toward the found form is a new mesh.
//
// Lengths in model units (the report says metres, as 52A's).

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/StructureSuggest.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::structure {

enum class FunicularMode { Auto = 0, Compression = 1, Tension = 2 };
enum class DeviationLevel { Small = 0, Medium = 1, Large = 2 };
const char* deviationLevelKey(DeviationLevel l);  // "small", "medium", "large"

// Default and limits of the mesh density (points).
constexpr int kFunicularNodesDefault = 1000;
constexpr int kFunicularNodesMin = 100;
constexpr int kFunicularNodesMax = 8000;
// The bands' upper limits as shares of the rise (the last band is open), and their colours (white to the diagram
// grammar's red, one hue).
constexpr int kDeviationBands = 6;
extern const double kDeviationBandTop[kDeviationBands - 1];  // 0.02, 0.05, 0.10, 0.15, 0.25
ON_Color deviationBandColor(int band);
// Reading thresholds (90th percentile of the deviation as a share of the rise) and the zone outline.
constexpr double kDeviationSmall = 0.05;
constexpr double kDeviationLarge = 0.15;
constexpr double kDeviationZone = 0.05;

struct FunicularRequest {
    std::vector<std::shared_ptr<const ON_Geometry>> forms;
    std::optional<double> groundZ;               // the ground level (model units); none: the forms' lowest point
    std::shared_ptr<const ON_Geometry> terrain;  // a terrain surface or mesh (instead of a level)
    std::vector<ON_3dPoint> supports;            // support points given (then no automatic search)
    double metersPerUnit = 0.001;
    int nodes = kFunicularNodesDefault;  // about how many points the net has
    FunicularMode mode = FunicularMode::Auto;
    double blend = 0;  // 0..1 toward the found form (0: no blend mesh)
    int marks = 3;     // the largest deviations marked
    // StructureSuggest's own options, for the ranking redone with the deviation.
    Use use = Use::Unknown;
    std::string material;
    std::vector<std::string> add;
    int count = 3;
};

struct DeviationBand {
    double lo = 0, hi = 0;  // shares of the rise (hi: 1e9 for the last)
    ON_Color color;
    ON_Mesh mesh;  // the form's part in this band, a hair off it
    double area = 0;
};
struct DeviationZone {
    std::vector<ON_Polyline> outline;  // the 5 % line round it (along the form's edge where it reaches one)
    ON_3dPoint centre;                 // area-weighted
    ON_3dPoint at;                     // its largest deviation
    double peak = 0;                   // share of the rise
    double area = 0;                   // model units²
    int sign = 0;                      // +1: the form above the found surface; -1: below
};
struct DeviationMark {
    ON_3dPoint at;
    double share = 0;  // of the rise
    int sign = 0;
};

struct FunicularResult {
    bool ok = false;
    std::string error;
    bool needSupports = false;  // nothing touches the ground and no supports were given
    Result read;                // 52A's reading, ranked with the deviation known
    bool tension = false;       // compared with a tension net (a saddle)
    std::string modeNote, modeNoteZh;  // why that path was taken (Auto)
    ON_Mesh design;   // the form in even triangles
    ON_Mesh found;    // the found form: the same points (in the same order) at their found places
    ON_Mesh blended;  // the blend (when asked)
    std::vector<double> deviation;  // per point, model units (NaN: on a piece with no support)
    std::vector<char> fixed;        // per point: held (a support; an edge point of a tension net)
    double rise = 0;                // model units: what the shares are of
    double maxShare = 0, p90Share = 0, meanShare = 0;
    ON_3dPoint maxAt = ON_3dPoint::UnsetPoint;
    int maxSign = 0;
    double index = -1;  // 0..1, for Request::deviation
    DeviationLevel level = DeviationLevel::Small;
    std::vector<DeviationBand> bands;
    std::vector<DeviationZone> zones;
    std::vector<DeviationMark> marks;
    int nodes = 0, triangles = 0, rounds = 0, solverSteps = 0, heldNodes = 0, unsupportedNodes = 0;
    double ms = 0;  // the whole run
    double blend = 0;
    double metersPerUnit = 0.001;
    std::vector<std::string> notes, notesZh;
};

FunicularResult funicular(const FunicularRequest& rq, const Library& lib = builtInLibrary());

// The design mesh's points moved toward the found mesh's (the same points): t = 0 the design, 1 the found form.
ON_Mesh blendToward(const ON_Mesh& design, const ON_Mesh& found, double t);
// 0..1 from the 90th percentile share (0.30 and more: 1).
double deviationIndex(double p90Share);
DeviationLevel deviationLevel(double p90Share);

// The report (counts, time, the deviation, the zones, the reading, the ranking with the deviation, the concept line).
std::string funicularReport(const FunicularResult& r, bool zh);
// The same as JSON (shares in percent; lengths in metres and in model units).
json::Value funicularJson(const FunicularResult& r);

}  // namespace dn::structure

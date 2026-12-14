// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41F (docs/commands/diagram.md, section 11): the Analysis command's work, without Qt. A few choices (which
// buildings, which analyses, where and when, the wind) become a node graph of the Environment pack's analysis nodes
// wired to its diagram kinds (41D); the graph is computed on its own (never in the user's node editor) and its analysis
// layers are drawn as sheets. The same graph can be made with Pick from Model nodes instead of the buildings' geometry,
// for the node editor ("Open in Node Editor"), so it can be tuned there.
//
// The Environment pack works in metres: the geometry goes into the graph scaled to metres and the layers come back
// scaled to the model's units.

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/AnalysisCode.h"
#include "core/DiagramAnalysis.h"
#include "core/Terrain.h"
#include "core/nodes/NodeGraph.h"

namespace dn {

struct AnalysisSetup {
    // What is analysed (casts shadows, blocks the wind and the view) and drawn as masses; the context is drawn as the
    // surroundings (white wire blocks) but blocks just the same. Model units.
    std::vector<std::shared_ptr<const ON_Geometry>> buildings, context;
    // Their objects' UUIDs ("{...}"), for the node editor's Pick from Model nodes (may be empty).
    std::vector<std::string> buildingRefs, contextRefs;
    double metersPerUnit = 1;
    ON_BoundingBox site;  // the analysed ground; unset: round the buildings (analysisSiteFor)
    // Card 46B: the ground the analyses stand on (a terrain mesh, or an open surface; model units; null: flat at the
    // site's lowest point). The sun hours and radiation grids lie on it (and it shades them), the wind's slice follows
    // it, and the sheets are drawn on it with its contours. Not a building: it is not drawn as a mass nor blocks as one.
    std::shared_ptr<const ON_Geometry> terrain;
    std::string terrainRef;  // its object's UUID, for the node editor's version

    bool sun = true, field = true, wind = true, sight = true;
    bool radiation = false;  // the field sheet: false = hours of direct sun on the day; true = a year's radiation
    std::string epw;         // radiation from this weather file; empty: a simple clear sky at the latitude
    bool fieldBoth = false;  // card 42D: the field sheet twice, sun hours and radiation (the first is `radiation`'s)
    std::string view;        // card 42D: "plan" or "axon" puts the sun, field, wind and sight sheets in that view; "": each its own

    double latitude = 31.23, longitude = 121.47, timeZone = 8;
    double north = 0;  // degrees north is turned anticlockwise from +y (the Environment pack's North)
    int month = 3, day = 21;
    double hour = 15;
    double windDirection = 225, windSpeed = 6;  // where it comes from (degrees clockwise from north), m/s at 10 m
    int quality = 2;                             // 1 fast, 2 normal, 3 fine (the ground grid and the wind's)
    // The user, 2026-11-26 ("这个版本也加上"): the plain heat maps (rainbow cells, black streamlines) instead of the
    // diagram grammar; the same results, drawn the usual way.
    bool heatMap = false;
    // Sight: where people look from, at what (model units; z is the eye's height). Empty: two places on the site's
    // south edge looking at a row along its north edge, at eye height.
    std::vector<ON_3dPoint> eyes, targets;

    // Card 42A (docs/commands/diagram.md, section 12): the second step.
    // Residential sunlight to the code (sheets "sunlight_code" on the facades and "sunlight_plan" each building's worst
    // floor): the standard day ("dahan" 大寒日, "dongzhi" 冬至日, "custom": month / day above), its effective period
    // (true solar time; the standard's for its days), the hours a floor needs, the window sill above each floor, the
    // floor height and the spacing of the points along a facade (metres).
    bool sunlightCode = false;
    std::string sunlightDay = "dahan";
    double sunlightHours = 2, sunlightStart = 8, sunlightEnd = 16;
    double sill = 0.9, floorHeight = 3, sampleSpacing = 3;
    // Radiation on the buildings' roofs and facades over a year (sheet "facade_radiation"), on patches of this size (m;
    // 0: from the quality).
    bool facadeRadiation = false;
    double patchSize = 0;
    // The year's wind (sheet "annual_wind"): this many directions (8 or 16), weighted by how often each blows: from the
    // EPW file (`epw`) when there is one, else these frequencies (one a direction, from north clockwise; any scale), else
    // even; windSpeed is then the mean speed at 10 m. Pedestrian comfort by Lawson's speed exceeded 5% of the time.
    bool annualWind = false;
    int windDirections = 8;
    std::vector<double> windFrequencies;
    // The wind's inflow turbulence is random but seeded: the same seed and inputs give the same field.
    int windSeed = 12345;
    // Titles and captions the user gave, by sheet kind ("sun", "hours", "radiation", "wind", "sight", "sunlight_code",
    // "sunlight_plan", "facade_radiation", "annual_wind"); empty: the defaults.
    std::map<std::string, std::string> titles, captions;
};

// The sunlight parameters of a setup (the standard day's date and period unless custom).
SunlightParams sunlightParamsOf(const AnalysisSetup& setup);

// Card 42A: what is computed outside the node graph or read across several of its nodes, kept with the graph.
struct AnalysisExtras {
    AnalysisSetup setup;               // a copy (the geometry is shared)
    SunlightResult sunlight;           // filled by runAnalysisGraph when setup.sunlightCode
    bool sunlightDone = false;
    double sunlightWeight = 0;         // its share of the progress bar
    FacadePatches patches;             // metres (the facade radiation's mesh, face by face)
    WindClimate climate;
    std::vector<nodes::NodeId> windByDirection;  // annual wind: one Wind Field node a direction (0, 360/n, ...)
    nodes::NodeId annualStream = 0;    // streamlines of the prevailing direction
    std::vector<ON_3dPoint> windPoints;  // the grid the wind is given on (metres)
    std::shared_ptr<const Terrain> ground;  // card 46B: setup.terrain as a height grid (metres); null: flat
};

// The analysed ground in model units: the setup's site, else the buildings' box with a margin (a fifth of its size, at
// least 15 m), flat at the buildings' lowest point.
ON_BoundingBox analysisSiteFor(const AnalysisSetup& setup);
// The default sight points (model units) for a site.
void analysisDefaultSight(const AnalysisSetup& setup, const ON_BoundingBox& site, std::vector<ON_3dPoint>& eyes, std::vector<ON_3dPoint>& targets);

// The graph's nodes the drawing reads, and how long each node is expected to take (for one progress bar).
struct AnalysisGraph {
    bool ok = false;
    std::string error;
    nodes::NodeId sun = 0, field = 0, wind = 0, sight = 0;  // the four diagram nodes (0: not asked for)
    std::vector<nodes::NodeId> nodes;                         // every node made, in the order made
    std::map<nodes::NodeId, double> weight;                   // a share of the whole run's time
    ON_BoundingBox site;                                      // model units
    double cell = 0;                                          // the ground grid, metres
    nodes::NodeId facade = 0;                                 // card 42A: Solar Radiation on the facade patches
    nodes::NodeId field2 = 0;                                 // card 42D: the second field sheet (fieldBoth)
    std::shared_ptr<AnalysisExtras> extras;                   // card 42A
};
// Makes the graph in `graph` (added to what is there, laid out left to right from x0, y0). modelRefs: the buildings
// and context come from Pick from Model nodes holding the setup's refs (the node editor's version; only right in a model
// in metres); else they are the geometry itself, scaled to metres. Fails (error) when the Environment pack is not loaded
// or nothing is asked for.
AnalysisGraph buildAnalysisGraph(const AnalysisSetup& setup, nodes::Graph& graph, bool modelRefs = false, double x0 = 0, double y0 = 0);

// Computes the graph (on the calling thread). progress(fraction, what) is called now and then; cancel stops it (false
// returned, "stopped"). A node's error is reported as `why` (the run goes on without it).
bool runAnalysisGraph(nodes::Graph& graph, const AnalysisGraph& ag, const std::atomic<bool>* cancel,
                      const std::function<void(double, const std::string&)>& progress, std::string* why);

// The drawing's request from the computed graph: one sheet per analysis asked for, in the order sun, field, wind, sight
// (sun and field axonometric, wind and sight plan), its layers scaled back to model units. `masses`: the buildings as
// the diagram draws them (their roles; the context with role "context").
AnalysisRequest analysisRequestFor(const AnalysisSetup& setup, const nodes::Graph& graph, const AnalysisGraph& ag, std::vector<DiagramObject> masses);

// Card 46B: a terrain (mesh, brep, surface; any units) as a height grid of about `cell` (same units); null when it has
// no faces seen from above.
std::shared_ptr<const Terrain> analysisGround(const ON_Geometry& terrain, double cell);

// A layer's coordinates times `s` (metres to model units).
void scaleAnalysisLayer(AnalysisLayer& layer, double s);

}  // namespace dn

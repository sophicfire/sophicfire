// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41D (docs/commands/diagram.md, section 10): analysis results drawn in the diagram grammar instead of rainbow heat
// maps. Sun: shadows pale grey, a yellow light wedge from the sun icon, the day's sun path as a thin arc. Sun hours and
// radiation: a single-hue ramp from the style, 4-5 bands with contour lines, no mesh lines. Wind: thin blue-grey
// streamlines whose dash length and weight follow the speed, small red see-through arrows where it is windy, the
// pedestrian comfort bands as a pale blue-grey ramp. Sight: thin lines, the blocked part red dashes. Every sheet has a
// legend, a scale bar and a north arrow in its text band.
//
// The results come as analysis layers: what the Environment pack's diagram kinds (diagram.sun, diagram.field,
// diagram.wind, diagram.sight) give as JSON text, so a node graph feeds the drawing and a changed parameter redraws it.
// The masses are drawn by the diagram engine (core/Diagram.h); this file adds the analysis under and over them.
// No Qt and no MCP here.

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"

namespace dn {

namespace nodes {
class Graph;
}

// One analysis result in model coordinates. `type` says which fields mean what:
//  "sun":    lines = shadow outlines (closed loops on the ground); sun = towards the sun; arcs = the day's sun path
//            (points on a sphere round `centre`); points = the sun at each hour step (on the same sphere); label = when.
//  "field":  points + values (one value a point: a mesh's face centres, a grid); quantity "radiation" / "hours" / any;
//            unit ("kWh/m²", "h"); thresholds (optional band edges, rising).
//  "wind":   points + vectors + values (speeds, m/s) + ratios (speed-up); lines = streamlines with lineValues (the speed
//            at each vertex); thresholds = the comfort band edges (default the style's: Lawson 4, 6, 8, 10 m/s).
//  "sight":  lines = sight lines that reach their target; lines2 = blocked ones, each split at `hits` (where the first
//            obstacle is, one a blocked line; unset: the whole line is blocked).
//  Card 42A:
//  "sunlight": points on the facades + vectors (their normals) + values (hours of sun on the standard day) + owners
//            (the building's index) + levels (floor, 1 = ground); thresholds = {hours required}; names = the
//            buildings' names; lines = each building's footprint box at its top; label = the standard day and period.
//  "facade": lines = patches of the roofs and facades (closed rings) + points (their centres) + vectors (normals) +
//            values; quantity "radiation", unit "kWh/m²".
//  "wind" with quantity "annual": values = the speed exceeded 5% of the time (the year's wind), rose = how often each
//            direction blows (from north clockwise), lines = the prevailing wind's streamlines.
struct AnalysisLayer {
    std::string type, quantity, unit, label;
    std::vector<std::vector<ON_3dPoint>> lines, lines2, arcs;
    std::vector<std::vector<double>> lineValues;
    std::vector<ON_3dPoint> points, hits;
    std::vector<ON_3dVector> vectors;
    std::vector<double> values, ratios, thresholds;
    std::vector<int> owners, levels;  // card 42A
    std::vector<std::string> names;   // card 42A
    std::vector<double> rose;         // card 42A
    ON_3dVector sun = ON_3dVector::UnsetVector;
    ON_3dPoint centre = ON_3dPoint::UnsetPoint;
};

// The JSON text of a layer (what a diagram node outputs; starts with {"sophicfire_diagram_layer":1) and back.
std::string analysisLayerJson(const AnalysisLayer& layer);
std::optional<AnalysisLayer> parseAnalysisLayer(const std::string& text, std::string* why = nullptr);
bool isAnalysisLayerText(const std::string& text);
// Every analysis layer a computed node graph holds in its outputs (node order), with the node's id.
struct GraphAnalysisLayer {
    unsigned long long node = 0;
    std::string nodeName;
    AnalysisLayer layer;
};
std::vector<GraphAnalysisLayer> analysisLayersFromGraph(const nodes::Graph& graph);

// One sheet (tile): what it shows and how.
struct AnalysisSheet {
    std::string kind;               // "sun", "radiation", "hours", "wind", "sight"; card 42A: "sunlight_code",
                                    // "sunlight_plan", "facade_radiation", "annual_wind" ("" : from the first layer's type)
    std::string title, caption;     // "SUN  日照", one sentence; empty: a default for the kind
    std::vector<AnalysisLayer> layers;
    DiagramViewKind view = DiagramViewKind::Axon;
    bool heatMap = false;           // the plain heat map (rainbow cells, mesh lines) for comparison
    // Card 44G: the view was asked for (view=plan / axon), not each kind's own. A sun hours or radiation sheet in its own
    // axonometric that would hide much of the ground behind the buildings is drawn in plan instead (the sheet's notes say
    // so); one asked for in axon stays so, and the notes suggest the plan.
    bool viewGiven = false;
};

struct AnalysisRequest {
    std::vector<DiagramObject> masses;   // the buildings (roles as in the diagram engine: "" a mass, "context" ...)
    std::vector<AnalysisSheet> sheets;
    ON_BoundingBox site;                 // the analysed ground (the lot line); unset: from the layers
    const DiagramStyle* style = nullptr; // null: the default
    int columns = 0;                     // 0: the analysis style's
    double metersPerUnit = 1;
    double north = 0;                    // degrees north is turned anticlockwise from +y (as the Environment pack)
    // Card 46B: the ground's height at (x, y) in model units (empty: flat at the site's lowest point): the ground layers
    // (bands, streamlines, the lot line) are drawn on it; and its contour lines (model units), drawn faint under them,
    // every fifth a little heavier.
    std::function<double(double, double)> groundAt;
    std::vector<std::vector<ON_3dPoint>> groundLines;
    std::vector<bool> groundMajor;
};

// The analysis style (data/diagram_styles/analysis/<style id>.json), parsed: the numbers the drawing uses.
struct AnalysisStyle {
    double width = 465, height = 440, band = 104, marginSide = 26, marginTop = 18, marginBottom = 8;
    int columns = 2;
    double titleY = 80, captionY = 61, ruleY = 48, keyY = 22, keySize = 9, swatch = 14, swatchHeight = 8;
    DiagramLine rule;
    DiagramColor keyColor;
    DiagramLine scaleBar;
    double scaleTick = 3, scaleTargetPx = 70, scaleSize = 8;
    DiagramColor northColor;
    double northLength = 15, northSize = 8;
    DiagramColor shadowFill;
    double shadowOpacity = 1;
    DiagramLine shadowEdge;
    std::string shadowLabel = "Shadow", shadowLabelZh = "阴影";
    double wedgeOpacity = 0.26, hourDot = 1.3, dome = 0.62;
    DiagramLine sunPath, horizon;
    std::string sunPathLabelZh = "太阳轨迹";
    std::vector<DiagramColor> rampSun, rampAir;
    int bands = 5;
    double contourWidth = 0.45, contourOpacity = 0.55;
    int smooth = 2, blur = 2;
    DiagramColor windColor;
    double windMinWidth = 0.35, windMaxWidth = 1.7, windOpacity = 0.9, dashOn = 2.2, dashOff = 1.3, streamSpacingPx = 7;
    double arrowRatio = 1.2, arrowSpacingPx = 26, arrowMinPx = 7, arrowMaxPx = 15, arrowWidth = 1.6;
    std::vector<double> comfortThresholds{4, 6, 8, 10};
    std::vector<std::string> comfortLabelsZh{"坐", "站", "慢走", "快走", "不适"};
    std::string windLineLabelZh = "流线", windArrowLabelZh = "风大";
    DiagramLine seen, blocked;
    double eye = 2.6, target = 2.2;
    std::string seenLabelZh = "看得见", blockedLabelZh = "被挡住";
    std::vector<DiagramColor> heatRamp;
    DiagramLine heatMeshLine;
    // Card 41F: streamlines end where the wind drops below this share of the site's brisk speed (its 90th percentile),
    // so the calm lee is left to the comfort tint; lines shorter than minLinePx are not drawn.
    double calmShare = 0.35, minLinePx = 22;
    // Card 41F: the sun path where a mass stands in front of it (dashed and faint, as the grammar's hidden edges).
    DiagramLine sunPathHidden;
};
// The analysis style that goes with a diagram style (the built-in one for Lineage when the style has none).
AnalysisStyle analysisStyleFor(const DiagramStyle& style);
std::optional<AnalysisStyle> parseAnalysisStyle(const std::string& json, const DiagramStyle& style, std::string* why = nullptr);

// The sheets as one diagram, a tile each, laid out in the analysis style's columns.
DiagramSheet buildAnalysisDiagram(const AnalysisRequest& request);
// The diagram checks (checkDiagram) tile by tile with each sheet's own view (a plan has no hidden edges to show).
DiagramCheck checkAnalysisDiagram(const DiagramSheet& sheet, const AnalysisRequest& request);

// ---- parts, for the tests

// Band edges for values: `bands` - 1 round numbers spread over the values' range (rising).
std::vector<double> analysisBandEdges(const std::vector<double>& values, int bands);
// The region where a regular grid's value is >= level, as closed rings (even-odd), in grid coordinates scaled to
// x0 + i * dx, y0 + j * dy (nx x ny nodes, row after row); the grid's border closes them.
std::vector<std::vector<ON_2dPoint>> analysisSuperlevel(const std::vector<double>& grid, int nx, int ny, double x0, double y0, double dx,
                                                        double dy, double level);
// The triangles of what blocks a view (breps meshed, meshes as they are); where the segment a-b first meets one of
// them (unset when it meets none).
std::vector<std::array<ON_3dPoint, 3>> analysisTriangles(const std::vector<DiagramObject>& objects);
ON_3dPoint analysisFirstHit(const ON_3dPoint& a, const ON_3dPoint& b, const std::vector<std::array<ON_3dPoint, 3>>& triangles);

}  // namespace dn

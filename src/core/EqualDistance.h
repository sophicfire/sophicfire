// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// EqualDistance (docs/commands/equal_distance.md): a surface, polysurface, SubD or mesh divided by the distance along it
// from starting points, curves or its open edges: equal-distance lines, separate strips between them, or the whole
// surface with every second band raised or sunk.
//
// How it works: the object as even triangles (EqualDistanceBase); the distance at each point by fast marching, each start's
// own front followed a little past where it meets the next, so the line where two fronts meet runs through the triangles
// exactly and the equal-distance lines fold sharply there (EqualDistanceField); then the triangles are cut at the levels.

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/nodes/MeasureFields.h"
#include "opennurbs.h"

namespace dn {

enum class EqualDistanceOutput { Lines, Strips, Relief };
enum class EqualDistanceProfile { Square, Round };

struct EqualDistanceOptions {
    double spacing = 0;   // the distance between lines; 0: worked out from `count`
    int count = 20;       // how many bands from the start to the farthest place (when spacing is 0)
    double smooth = 0;    // 0..100: rounds the folds where fronts meet
    EqualDistanceOutput output = EqualDistanceOutput::Strips;
    double stripWidth = 100;   // Strips: per cent of the spacing each strip is wide (under 100: gaps between)
    double thickness = 0;      // Strips: 0 a sheet, above 0 a solid this thick. Relief: a back this far behind (open objects)
    int colors = 2;            // Strips: how many colours in turn (1..12)
    double height = 0;         // Relief: up (above 0) or down (a groove); 0: a fifth of the spacing up
    double reliefWidth = 50;   // Relief: per cent of the spacing the raised band is wide
    EqualDistanceProfile profile = EqualDistanceProfile::Square;
};

// The object as even, welded triangles about `edge` long.
struct EqualDistanceBase {
    nodes::measure::TriMesh mesh;
    double edge = 0, area = 0, diagonal = 0;
    std::shared_ptr<const ON_Geometry> source;  // what it was made from
    std::shared_ptr<const nodes::measure::RayTree> tree;
    bool empty() const { return mesh.t.empty(); }
};
// `spacing` (0: not known yet): lines closer together get smaller triangles, as far as a sensible size allows.
EqualDistanceBase equalDistanceBase(const std::shared_ptr<const ON_Geometry>& g, double spacing, std::string* why = nullptr);
// Whether the triangles are too coarse for this spacing and smaller ones would help.
bool equalDistanceNeedsFiner(const EqualDistanceBase& b, double spacing);

// The starts: each entry is one start (a point, or a curve's points close together); `edges` the object's open edges too.
struct EqualDistanceStarts {
    std::vector<std::vector<ON_3dPoint>> starts;
    bool edges = false;
    bool empty() const { return starts.empty() && !edges; }
};

// The distance at every point of the triangles (split where fronts meet); -1 where no start reaches.
struct EqualDistanceField {
    nodes::measure::TriMesh mesh;
    std::vector<double> distance;
    std::vector<ON_3dVector> normal;
    double farthest = 0;
    bool empty() const { return mesh.t.empty(); }
};
EqualDistanceField equalDistanceField(const EqualDistanceBase& b, const EqualDistanceStarts& s, double smooth, std::string* why = nullptr);

double equalDistanceSpacing(const EqualDistanceField& f, const EqualDistanceOptions& o);

// The lines at spacing, 2 x spacing ... as points on the triangles (a closed one repeats its first point).
struct EqualDistanceLine {
    std::vector<ON_3dPoint> points;
    int level = 1;
    bool closed = false;
};
std::vector<EqualDistanceLine> equalDistanceLines(const EqualDistanceField& f, double spacing);
// A line as a curve: smooth between its folds, on the exact surface where the object is one.
std::unique_ptr<ON_Curve> equalDistanceCurve(const EqualDistanceLine& l, const EqualDistanceBase& b);

struct EqualDistanceStrip {
    ON_Mesh mesh;
    int band = 0;  // 0 from the start to the first line
};
std::vector<EqualDistanceStrip> equalDistanceStrips(const EqualDistanceField& f, const EqualDistanceOptions& o);
// The whole surface with its bands raised or sunk, one mesh.
ON_Mesh equalDistanceRelief(const EqualDistanceField& f, const EqualDistanceOptions& o);

// The strips' colours: `band`'s of `colors` in turn.
ON_Color equalDistanceColor(int band, int colors);

}  // namespace dn

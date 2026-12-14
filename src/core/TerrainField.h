// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45D (docs/commands/procedural_architecture.md, "45D 地形"): heightfield terrain as a chain of operations on the
// batch-15 Terrain grid (core/Terrain.h): building it from contours, scattered points or a mesh (a thin-plate spline with
// a little tension, fitted coarse to fine), fractal noise, smoothing, terracing, grading pads (a level with cut and fill
// slopes at a gradient, the volumes reported, the level found that balances cut and fill), simple hydraulic erosion
// (droplets), contours, slope and aspect, masks by slope, height and distance to curves, and draping roads and
// buildings onto it. Our own algorithms, written from public descriptions (thin-plate splines with tension as in
// surface gridding, value noise, droplet erosion); no GPL code. No Qt.

#include <atomic>
#include <optional>
#include <string>
#include <vector>

#include "core/Terrain.h"
#include "opennurbs.h"

namespace dn::tfield {

// ---- building a terrain
struct FitSettings {
    double cell = 1;        // the grid's cell (model units)
    double margin = 0;      // ground added round the input's extent
    double tension = 0.25;  // 0: the smoothest surface (may bulge between contours); 1: tighter, closer to a membrane
    const std::atomic<bool>* cancel = nullptr;
};
// A surface through scattered heights (survey points, points along contours): the smoothest that passes through them.
std::optional<Terrain> fromPoints(const std::vector<ON_3dPoint>& pts, const FitSettings& s, std::string* why = nullptr);
// Contour curves, each at its own height (points along them about a third of a cell apart).
std::optional<Terrain> fromContours(const std::vector<const ON_Curve*>& curves, const FitSettings& s, std::string* why = nullptr);
// A mesh seen from above: each grid point takes the mesh's highest point over it; the holes filled smoothly.
std::optional<Terrain> fromMesh(const ON_Mesh& mesh, const FitSettings& s, std::string* why = nullptr);
// A rectangle from (x0, y0), `height` high at its middle, rising `grade` (rise over run) towards `direction` degrees
// (0: north, +y; 90: east).
std::optional<Terrain> plane(double x0, double y0, double width, double length, double cell, double height, double grade,
                             double direction, std::string* why = nullptr);

// ---- shaping
// Fractal value noise added: `amplitude` (heights from -amplitude to +amplitude about), features `wavelength` across,
// `octaves` layers (each half the size and half the height); the same seed gives the same ground.
void addNoise(Terrain& t, double amplitude, double wavelength, int octaves, unsigned seed);
// Smoothing by a [1 2 1] kernel `passes` times; `strength` 0..1 blends from the old ground.
void smooth(Terrain& t, int passes, double strength = 1);
// Terraces every `step` (from `base`): `sharpness` 1 gives flat treads with steep risers a cell wide, 0 leaves it as it was.
void terrace(Terrain& t, double step, double sharpness, double base = 0);

// ---- grading pads
struct Pad {
    std::vector<ON_2dPoint> outline;  // closed (first point not repeated)
    double level = 0;
    bool balance = false;             // find the level where cut equals fill
};
struct GradeSettings {
    double cutRatio = 1.5;   // cut slopes: horizontal over vertical (1.5 = 1:1.5)
    double fillRatio = 2;    // fill slopes
    // Card 46E: balance all the pads together: every pad keeps its level relative to the others (its given level, or
    // for a pad marked `balance` the mean ground under it) and one shift for all is found where the total cut equals the
    // total fill. False: each `balance` pad balances its own cut and fill (45D).
    bool together = false;
};
struct PadResult {
    double level = 0, cut = 0, fill = 0;  // volumes in model units cubed (together: what this pad's grading moved)
};
// The ground inside each pad made its level; outside, the ground meets the old ground along cut and fill slopes. Pads
// one after another (a later pad grades the ground the earlier left). `dz` (optional): new minus old height at every point.
std::vector<PadResult> grade(Terrain& t, const std::vector<Pad>& pads, const GradeSettings& s, std::vector<double>* dz = nullptr);
// Card 46E: the shift `together` grading found (0 when not together), from the last call on this thread.
double lastTogetherShift();
// The volume between two grids of the same shape: cut (where `after` is lower) and fill (where it is higher).
void volumes(const Terrain& before, const Terrain& after, double& cut, double& fill);

// ---- erosion (droplets running downhill picking up and dropping sediment)
struct ErodeSettings {
    int droplets = 20000;
    unsigned seed = 1;
    double inertia = 0.1;       // 0: water follows the slope at once; 1: keeps its way
    double capacity = 4;        // how much sediment water can carry, per unit of speed and slope
    double erosion = 0.3;       // how much of the room left is picked up a step
    double deposition = 0.3;    // how much of the excess is dropped a step
    double evaporation = 0.02;  // water lost a step
    int steps = 60;             // a droplet's life
    double radius = 2;          // cells the erosion spreads over
    const std::atomic<bool>* cancel = nullptr;
};
// Heights stay within the old lowest and highest.
void erode(Terrain& t, const ErodeSettings& s);

// ---- reading
// Slope in degrees and aspect (the way the ground faces downhill, degrees clockwise from north; -1 where flat) at every point.
void slopeAspect(const Terrain& t, std::vector<double>& slope, std::vector<double>& aspect);
// Contour lines at `level` (polylines joined end to end, closed where they close).
std::vector<ON_Polyline> contoursAt(const Terrain& t, double level);
// Every `interval` from `base`; `levels` gets each line's height.
std::vector<ON_Polyline> contours(const Terrain& t, double interval, double base, std::vector<double>& levels);
// Lines where a field over the grid points crosses `level` (marching squares).
std::vector<ON_Polyline> fieldLines(const Terrain& t, const std::vector<double>& field, double level, double z = 0, bool onGround = true);

// ---- masks and distances
// A curve as a polyline seen from above (z kept), points about `spacing` apart (a polyline's own points kept).
ON_Polyline curvePolyline(const ON_Curve& c, double spacing);
bool insidePolygon(const std::vector<ON_2dPoint>& poly, double x, double y);
// The distance from every grid point to the nearest of the polylines (seen from above; 0 inside closed ones), counted up
// to `reach` (further: `reach`).
std::vector<double> distanceTo(const Terrain& t, const std::vector<ON_Polyline>& lines, double reach);
struct MaskSettings {
    double slopeMin = 0, slopeMax = 90;    // degrees
    double heightMin = -1e300, heightMax = 1e300;
    double distance = 0;                   // keep this far from the curves
    double falloff = 2;                    // model units (height and distance) the mask fades over; slopes over 2 degrees
};
// 1 where every rule holds, 0 where one fails, in between along the edges.
std::vector<double> mask(const Terrain& t, const MaskSettings& s, const std::vector<ON_Polyline>& avoid);

// ---- draping
// Heights under a footprint (inside a closed outline and along it): lowest, mean and highest.
struct Under {
    double low = 0, mean = 0, high = 0;
    int count = 0;
};
Under heightsUnder(const Terrain& t, const std::vector<ON_2dPoint>& outline);
// A road's line on the ground: points about `spacing` apart at the ground's height plus `offset`, its profile smoothed
// over `smoothLength` (a moving average along it; 0: the ground's own ups and downs).
ON_Polyline followGround(const Terrain& t, const ON_Curve& c, double spacing, double offset, double smoothLength);
// Card 46E: a road's grade held to `maxGrade` (rise over run, e.g. 0.08 = 8 %). What the profile does against it:
struct ProfileReport {
    double steepest = 0;      // the steepest grade along the line (after easing, when eased)
    double steepestGround = 0;  // before easing: the profile that follows the (smoothed) ground
    double overLength = 0;    // length steeper than the limit (before easing)
    double atLength = 0;      // where along the line the steepest was (before easing)
    double maxCut = 0, maxFill = 0;  // eased: deepest cut into and highest fill over the ground
    bool eased = false;
};
// The same, then, when `ease` and `maxGrade` > 0, the profile eased to the limit: the middle of the highest profile
// under it and the lowest over it that keep the grade (so it stays as close to the ground as the limit allows, cutting
// crests and filling dips about equally).
ON_Polyline followGround(const Terrain& t, const ON_Curve& c, double spacing, double offset, double smoothLength, double maxGrade, bool ease,
                         ProfileReport* report);

}  // namespace dn::tfield

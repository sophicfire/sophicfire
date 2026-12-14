// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 42A (docs/commands/diagram.md, section 12): the Analysis command's second step, without Qt.
//
//  - Residential sunlight to the code: hours of direct sun on a standard day (大寒 or 冬至), counted only inside the
//    effective sunlight period in true solar time, at window-sill points on each floor of each facade; a floor passes
//    when its worst point gets the required hours. The idea follows the public Chinese residential sunlight rules
//    (GB 50180-2018《城市居住区规划设计标准》, the table of residential sunlight standards; the calculation parameters in
//    GB/T 50947-2014《建筑日照计算参数标准》). Summarised in our own words in diagram.md 12.1; not the standard's text.
//  - Facade patches: every face of the buildings cut into small patches (planar faces on a grid in the face's plane),
//    for radiation on roofs and facades.
//  - The year's wind: the wind field for 8 or 16 directions combined with how often each blows (from an EPW file's
//    hourly wind, given frequencies, or even), as the speed exceeded 5% of the time at each place, which the Lawson
//    criteria band (T. V. Lawson, "Building Aerodynamics", Imperial College Press 2001; the London Docklands version).

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <opennurbs.h>

namespace dn {

// ---------------------------------------------------------------- residential sunlight (日照标准)

// The standard days and their effective periods (true solar time), as GB 50180-2018 sets them out.
struct SunlightStandard {
    const char* id;     // "dahan", "dongzhi"
    const char* zh;     // "大寒日"
    int month, day;     // in 2026
    double start, end;  // effective period, true solar hours
};
const SunlightStandard* sunlightStandard(const std::string& id);  // null: unknown
const std::vector<SunlightStandard>& sunlightStandards();

struct SunlightParams {
    double latitude = 31.23, longitude = 121.47, timeZone = 8, north = 0;
    int year = 2026, month = 1, day = 20;  // 大寒 2026
    double start = 8, end = 16;            // effective period, true solar time
    double required = 2;                   // hours a floor needs
    double sill = 0.9, floorHeight = 3, spacing = 3;  // metres: sill above each floor, floor to floor, along the facade
    double stepMinutes = 1;                // time step
    double metersPerUnit = 1;
    std::string label;                     // "大寒日 2 h" for the legend
    // Card 46B: no window points on a facade where another building stands against it (a party wall: the point's
    // outward probe meets something within 0.3 m), nor on the faces given here (each building's blank walls, as
    // triangles in model units: sunlightBlankFaces).
    bool skipParty = true;
    std::vector<std::vector<std::array<ON_3dPoint, 3>>> blank;
};

struct SunlightSample {
    ON_3dPoint p;     // on the facade, model units
    ON_3dVector n;    // the facade's outward normal
    int building = 0, floor = 0;  // floor 1 = the ground floor
    double hours = 0;
};
struct SunlightRow {
    int building = 0, floor = 0, samples = 0, failing = 0;
    double minHours = 0;
    bool pass = true;
};
struct SunlightResult {
    std::vector<SunlightSample> samples;
    std::vector<SunlightRow> rows;  // building by building, floor by floor
    SunlightParams params;
    std::vector<std::string> names;  // "1#" ...
    double seconds = 0;
    // Card 46B: facades (a building's faces in one plane) left without window points: against another building, blank
    // (the mass's face attribute), and the points dropped where only part of a facade touches.
    int partyFacades = 0, blankFacades = 0, partyPoints = 0;
};

// The sun's directions over the effective period (unit vectors, x east, y north, z up, turned by North) at the step,
// only those above the horizon; minutesEach: the time each stands for.
std::vector<ON_3dVector> sunlightVectors(const SunlightParams& p, double* minutesEach = nullptr);
// The hours at every sample point of every building's facades (only the facades that could get the required hours
// with nothing in the way); `blockers` are the buildings and everything round them. Model units.
SunlightResult computeSunlight(const std::vector<std::shared_ptr<const ON_Geometry>>& buildings,
                               const std::vector<std::shared_ptr<const ON_Geometry>>& blockers, const SunlightParams& p,
                               const std::atomic<bool>* cancel = nullptr, const std::function<void(double)>& progress = {});
// Hours of sun at one point facing `n`, with what blocks (triangles) in the way (the core of computeSunlight; tests).
double sunlightHoursAt(const ON_3dPoint& p, const ON_3dVector& n, const std::vector<std::array<ON_3dPoint, 3>>& blockers,
                       const SunlightParams& params);
// Card 43D: the hours at given points (window positions), each facing its normal, counted as computeSunlight counts them;
// `blockers` are the buildings and everything round them. Model units. On all cores; stops early on `cancel`.
std::vector<double> sunlightHoursAtPoints(const std::vector<ON_3dPoint>& points, const std::vector<ON_3dVector>& normals,
                                          const std::vector<std::shared_ptr<const ON_Geometry>>& blockers, const SunlightParams& p,
                                          const std::atomic<bool>* cancel = nullptr);
// Every face of the geometry as triangles (breps and extrusions meshed), whatever its role.
std::vector<std::array<ON_3dPoint, 3>> geometryTriangles(const std::vector<std::shared_ptr<const ON_Geometry>>& g);
// Card 46B: a mass's blank walls as triangles: its faces whose attribute (attrs: the node attributes, or null to read
// them from the geometry, as baked) says no windows: window "none" / "blank" / "solid" or 0 (Element Code's number),
// or a group or number party / blank set.
std::vector<std::array<ON_3dPoint, 3>> sunlightBlankFaces(const ON_Geometry& g, const void* attrs = nullptr);
// A table as text (tab-separated, a header line), for export and MCP.
std::string sunlightTable(const SunlightResult& r);

// ---------------------------------------------------------------- facade patches

struct FacadePatches {
    std::vector<std::vector<ON_3dPoint>> rings;  // each patch's corners (closed implicitly), counter-clockwise from outside
    std::vector<ON_3dPoint> centres;
    std::vector<ON_3dVector> normals;
    std::vector<int> owner;  // the building's index
};
// Patches of about `size` (model units) over every face of the buildings (roofs and facades; faces looking down left
// out).
FacadePatches facadePatches(const std::vector<std::shared_ptr<const ON_Geometry>>& buildings, double size);
// The patches as a mesh (a face each, in order).
std::shared_ptr<ON_Mesh> facadeMesh(const FacadePatches& p);

// ---------------------------------------------------------------- the year's wind

struct WindClimate {
    int sectors = 8;
    std::vector<double> frequency;              // share of the hours each sector blows (sums to 1 - calm)
    std::vector<std::vector<double>> speeds;    // EPW: the sector's hourly speeds at 10 m, m/s (empty: Weibull)
    double mean = 5;                            // without speeds: each sector's mean speed (Weibull k = 2)
    double calm = 0;                            // share of calm hours
    std::string source;                         // "EPW", "given", "even"
};
// From an EPW file's hourly wind (direction field 21, speed field 22); calm below 0.5 m/s. False and why when unreadable.
bool windClimateFromEpw(const std::string& path, int sectors, WindClimate& out, std::string* why);
// Given frequencies (any scale; empty: even) and a mean speed at 10 m.
WindClimate windClimateGiven(int sectors, const std::vector<double>& frequencies, double mean);
// The share of the time the speed at a place is above `speed`, given each sector's speed there per 1 m/s of the
// reference wind (ratio[sector]).
double windExceedance(const WindClimate& c, const std::vector<double>& ratio, double speed);
// The speed exceeded `share` of the time (0.05: Lawson's), m/s.
double windSpeedExceeded(const WindClimate& c, const std::vector<double>& ratio, double share = 0.05);
// The sector the wind blows from most.
int windPrevailing(const WindClimate& c);

}  // namespace dn

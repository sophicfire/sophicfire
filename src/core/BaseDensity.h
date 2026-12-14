// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card CAGE4 (docs/commands/section_cage.md, "CAGE4"): is a base cage's loop density moderate? Neither as few loops as
// possible nor as many: fine enough to hold the form, finer where it bends, calm and even where it is flat, sizes
// changing gradually. Measured on the control net, per face:
//   angle per span  how far the surface normal turns across the face (the larger of its two directions: the mean of
//                   the normal's turn at its two opposite edges). About 8 to 20 degrees holds a bend; above about 25 the
//                   form is carried by too few spans (add a loop there); below about 3 on a small face the loops are
//                   closer than the form needs (remove one), while a flat panel's large faces with little turn are fine.
//   size grading    across an edge the larger face's size (the square root of its area) over the smaller's: at most
//                   about 1.5 on a smooth surface. Creased edges, open edges and the narrow faces of a support pair
//                   beside a tight turn are exempt.
// Reported per region (the length cut in five, each in a lower and an upper half) as too coarse / good / too dense, with
// where to add or remove a loop, and a summary. Methods only: nothing here knows what the object is. No Qt.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SubDNet;

struct BaseDensityLimits {
    double coarseDeg = 25;     // a span turning more than this: too coarse (add a loop)
    double goodLo = 8, goodHi = 20;  // the band a bending span should turn (reported; the aim of Points=auto)
    double denseDeg = 3;       // a span turning less than this on a curved stretch or a tiny face: too dense
    double grading = 1.5;      // the most a face's size may step to its neighbour's on a smooth surface
    double tinyShare = 0.012;  // a face under this share of the object's diagonal counts as tiny
    double regionShare = 0.15; // a region is too coarse (dense) when more than this share of its area is
    int lengthAxis = -1;       // -1: the object's longest side
};

struct BaseDensityRegion {
    std::string name;        // "along 0-20 %, lower" ...
    int faces = 0;
    double area = 0;
    double coarse = 0, good = 0, dense = 0, support = 0;  // shares of its area
    int gradingSteps = 0;    // edges inside it where the size steps by more than the limit
    double worstAngle = 0;   // its largest angle per span (degrees, support faces left out)
    ON_3dPoint worstAt = ON_3dPoint::UnsetPoint;
    std::string verdict;     // too coarse, good, too dense
    std::string advice;      // where to add or remove a loop
};

struct BaseDensityReport {
    bool ok = false;
    std::string why;
    int faces = 0;
    int lengthAxis = 0, upAxis = 2;
    double area = 0;
    double coarseShare = 0, goodShare = 0, denseShare = 0, supportShare = 0;  // of the whole area
    double medianAngle = 0, p90Angle = 0;  // degrees per span (support faces left out)
    double inBandShare = 0;                // of the bending faces (over denseDeg), the share within goodLo..goodHi
    int gradingChecked = 0, gradingSteps = 0;
    double gradingWorst = 1;
    ON_3dPoint gradingWorstAt = ON_3dPoint::UnsetPoint;
    std::vector<BaseDensityRegion> regions;
    std::vector<std::string> advice;       // the regions' advice, worst first
    // Per face (the net's order): the angle per span (degrees), its class (0 good, 1 coarse, 2 dense, 3 support).
    std::vector<double> faceAngle;
    std::vector<int> faceClass;
};

BaseDensityReport analyzeBaseDensity(const SubDNet& net, const BaseDensityLimits& lim);
BaseDensityReport analyzeBaseDensity(const ON_SubD& s, const BaseDensityLimits& lim);

// One line: "good on 87 % of the area (coarse 9 %, dense 4 %), ...".
std::string baseDensitySummary(const BaseDensityReport& r, const BaseDensityLimits& lim);

}  // namespace dn

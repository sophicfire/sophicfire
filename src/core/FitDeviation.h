// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card FIT-C (docs/commands/fit_to_reference.md): deviation for fitting a model to a reference. One way at a time
// (ours to the reference: how far our surface strays; the reference to ours: what of it we miss), mean, p95 and max,
// per region (a box, a set of our SubD faces, or some of our objects), only one side of a mirror plane (a half model),
// and a colour map of ours (bands from near to far, as mesh objects).
//
// Points are spread over each side by area (a SubD on its smooth surface, a level or more subdivided, each point knowing
// its control face) and measured to the other side's triangles; the mean and p95 are weighted by area.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

struct FitRegion {
    std::string name;
    std::optional<ON_BoundingBox> box;  // points inside it
    std::vector<int> faces;             // our SubD's control faces (by id; a mesh's faces by index)
    std::vector<ObjectId> ids;          // our objects among `ours`
};

struct FitDeviationRequest {
    std::vector<ObjectId> ours, reference;
    std::string way = "both";           // "to" (ours to the reference), "from" (the reference to ours), "both"
    int halfAxis = -1;                  // 0 x, 1 y, 2 z: only the side of this plane where ours lies (a half model)
    double halfAt = 0;
    int halfSide = 0;                   // +1 / -1, 0: the side ours is on
    std::vector<FitRegion> regions;
    int samples = 8000;                 // points spread over each side
};

struct FitStats {
    bool done = false;
    int n = 0;
    double mean = 0, p95 = 0, max = 0;
    ON_3dPoint maxAt = ON_3dPoint::UnsetPoint, nearest = ON_3dPoint::UnsetPoint;
    // Card SCULPT-AI-D (docs/commands/sculpt_ai.md): the sides. Where ours lies outside the reference there is too much
    // of it, where it lies inside too little; told both ways (measured from ours: is this point of ours outside the
    // reference; measured from the reference: is this point of the reference inside ours). Distances without sign;
    // shares of the area measured (what is left lies on the other within the tolerance).
    bool sided = false;
    double signedMean = 0;  // too much counted positive, too little negative, over all the area measured
    double moreShare = 0, moreMean = 0, moreMax = 0;
    double lessShare = 0, lessMean = 0, lessMax = 0;
    ON_3dPoint moreMaxAt = ON_3dPoint::UnsetPoint, moreNearest = ON_3dPoint::UnsetPoint;
    ON_3dPoint lessMaxAt = ON_3dPoint::UnsetPoint, lessNearest = ON_3dPoint::UnsetPoint;
};

struct FitWay {
    FitStats all;
    std::vector<FitStats> regions;      // as the request's regions
    // How the sides were told: "winding" (the other side is a closed surface: inside it or not), "normals" (it is open:
    // the side its normals point to counts as outside), "" not told.
    std::string sidesBy;
};

struct FitDeviationResult {
    FitWay to, from;                    // ours to the reference, the reference to ours
    std::string why;                    // set: not measured
    std::string half;                   // "y >= 0" when a half was measured
    double size = 0;                    // the reference's box diagonal
};

FitDeviationResult measureFitDeviation(const Document& doc, const FitDeviationRequest& req);

// Card SCULPT-AI-D: ours against the reference by volume, on a grid of cells (a cell is in a shape when its middle is
// inside it: winding number above one half, so small holes do not leak). Too much: cells ours fills and the reference
// does not; too little: cells the reference fills and ours does not. The places are cells of one kind that touch
// (faces, edges or corners), the largest by volume first. It measures; it changes nothing.
struct VolumeDiffRequest {
    std::vector<ObjectId> ours, reference;
    double cell = 0;   // the cells' size in model units (0: the two shapes' box's longest side / `cells`)
    int cells = 96;
};
struct VolumeDiffRegion {
    bool more = true;                       // too much (else too little)
    double volume = 0;
    int cells = 0;
    ON_3dPoint centre = ON_3dPoint::Origin; // of its cells
    ON_3dVector size = ON_3dVector::ZeroVector;
    double thick = 0;                       // how far its deepest cell lies from the other shape's surface, plus half a cell
    ON_3dPoint deepestAt = ON_3dPoint::Origin;
};
struct VolumeDiffResult {
    std::string why;                        // set: not measured
    double cell = 0;
    size_t cellsInGrid = 0;
    double ours = 0, reference = 0, common = 0, more = 0, less = 0;  // volumes, by cells
    std::vector<VolumeDiffRegion> regions;  // the largest first, at most 8
    int moreRegions = 0, lessRegions = 0;   // all of them
    std::vector<std::string> notes;
};
VolumeDiffResult measureVolumeDiff(const Document& doc, const VolumeDiffRequest& req, const std::function<bool(double)>& progress = {});

// The colour map: our surface in `bands` bands of distance to the reference (0 to `top`; 0: the p95 of ours to it),
// each a mesh object coloured green (near) through yellow to red (far), named "deviation <lo>-<hi>", in a group. Gives
// the new ids; `text` says what each band holds.
std::vector<ObjectId> addDeviationMap(Document& doc, const FitDeviationRequest& req, double top, int bands, std::string* text);

}  // namespace dn

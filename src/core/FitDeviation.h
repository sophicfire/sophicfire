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
};

struct FitWay {
    FitStats all;
    std::vector<FitStats> regions;      // as the request's regions
};

struct FitDeviationResult {
    FitWay to, from;                    // ours to the reference, the reference to ours
    std::string why;                    // set: not measured
    std::string half;                   // "y >= 0" when a half was measured
    double size = 0;                    // the reference's box diagonal
};

FitDeviationResult measureFitDeviation(const Document& doc, const FitDeviationRequest& req);

// The colour map: our surface in `bands` bands of distance to the reference (0 to `top`; 0: the p95 of ours to it),
// each a mesh object coloured green (near) through yellow to red (far), named "deviation <lo>-<hi>", in a group. Gives
// the new ids; `text` says what each band holds.
std::vector<ObjectId> addDeviationMap(Document& doc, const FitDeviationRequest& req, double top, int bands, std::string* text);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PushPull (docs/commands/push_pull.md): a planar face of a solid, or the region a closed curve drawn on one encloses,
// pulled out (material added) or pushed in (material taken away) along the face's normal.

#include <memory>
#include <optional>
#include <string>

#include "opennurbs.h"

namespace dn {

struct PushPullResult {
    std::unique_ptr<ON_Brep> brep;  // the solid as it is after; null when refused (why says so)
    std::string why;
};

// The region pushed or pulled: a face of its own (in the face's plane), and the face's outward normal.
struct PushPullRegion {
    std::unique_ptr<ON_Brep> region;
    ON_3dVector normal = ON_3dVector::UnsetVector;
    int face = -1;  // the solid's face it lies on
};

// Face `face` of the solid as the region (planar faces only).
std::optional<PushPullRegion> faceRegion(const ON_Brep& solid, int face, double tol, std::string& why);
// The area a closed planar curve encloses, on the solid's planar face it lies on.
std::optional<PushPullRegion> curveRegion(const ON_Brep& solid, const ON_Curve& outline, double tol, std::string& why);

// The region moved `distance` along its normal (positive: out, adding material; negative: in, taking it away).
PushPullResult pushPull(const ON_Brep& solid, const PushPullRegion& region, double distance, double tol);

// The block that would be added or taken away (for previews).
std::unique_ptr<ON_Brep> pushPullBlock(const PushPullRegion& region, double distance, double tol);

}  // namespace dn

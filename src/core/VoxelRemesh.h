// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// VoxelRemesh (docs/commands/remesh_retopo.md): meshes, SubD objects and surfaces (several at once, overlapping ones
// merged into one) laid out again as one closed mesh of even triangles.
//
// How (our own code, VoxelField.h): the pieces' signed distance on a grid of voxels, inside where their winding number
// is above one half (so holed and open pieces still close up, and overlaps merge); the surface where it is 0; a few
// rounds of shrink-free smoothing; then even triangles of about a voxel's size, put back on that surface (IsoRemesh.h).

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct VoxelRemeshSettings {
    int resolution = 128;    // voxels along the pieces' longest side
    double voxelSize = 0;    // > 0: this voxel size instead of `resolution`
    int smooth = 2;          // smoothing rounds on the voxel surface
    // The sculpt mask (docs/commands/sculpt.md) carried onto the result by the command (transferSculptMask).
    bool keepMask = true;
    bool outputSubD = false; // the command then quad-remeshes the result (QuadRemesh) into a SubD
    bool deleteInput = false;
};

// Runs of more voxels than this go to the background in the app (progress on the command line, Esc stops).
constexpr double kVoxelRemeshBackground = 256.0 * 256.0 * 256.0;
// No more voxels than this (the voxel size grows instead).
constexpr double kVoxelRemeshMaxVoxels = 160e6;

// The voxel size for these settings over this box (grown to stay under kVoxelRemeshMaxVoxels), and how many voxels.
double voxelRemeshStep(const ON_BoundingBox& box, const VoxelRemeshSettings& s, double* voxels = nullptr);

struct VoxelRemeshResult {
    bool ok = false;
    std::string why;
    ON_Mesh mesh;
    double voxel = 0;
    double voxels = 0;
};

// `progress` (0..1) gives false to stop (why = "Cancelled.").
VoxelRemeshResult voxelRemesh(const std::vector<const ON_Mesh*>& pieces, const VoxelRemeshSettings& s,
                              const std::function<bool(double)>& progress = {});

}  // namespace dn

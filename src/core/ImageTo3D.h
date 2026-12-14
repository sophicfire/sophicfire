// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card I3D (docs/commands/image_to_3d_launcher.md): bringing a mesh made on an image-to-3D platform back as a reference.
// No importer of its own: it is the existing Import with card 39Y's Orient=Yes (up +z, mirror plane onto x = 0, on the
// ground, centred, sized to a known height), card 39N's reference state (AsReference=Yes) and Layer="Image to 3D", one
// command and so one undo step. This file builds that command's options and reads what it did into one line.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// The layer generated meshes go on.
inline constexpr const char* kImageTo3DLayer = "Image to 3D";

// Import's arguments for `path`: quoted, AsReference=Yes Orient=Yes Layer="Image to 3D", and Height=<height> when it is
// above 0 (in model units; 0: not scaled).
std::string imageTo3DImportArgs(const std::string& path, double height);

// What one import did, read from the objects and Import's answer.
struct ImageTo3DResult {
    int objects = 0;
    long faces = 0;
    double sx = 0, sy = 0, sz = 0;  // the bounding box's size after
    std::string turned;             // Orient's turn ("none (+z is up already)", "+y up to +z: 90 degrees about x")
    double scale = 0;               // 0: not scaled
    std::string mirror;             // the mirror plane found ("a clear mirror", "roughly mirrored" ...), empty: none
    bool mirrorAligned = false;     // turned onto x = 0
    double mirrorTurn = 0;          // degrees about z
};

// `ids` the objects Import made; `report` its answer.
ImageTo3DResult imageTo3DResult(const Document& doc, const std::vector<ObjectId>& ids, const std::string& report);

// The one line in English (the window builds its own in the interface language from the same fields).
std::string imageTo3DLine(const ImageTo3DResult& r);

}  // namespace dn

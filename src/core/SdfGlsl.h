// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37C (docs/commands/batch37_plan.md, docs/commands/sdf.md): an SDF object's tree made into GLSL, so the viewport
// draws the distance field itself (ray marching on the graphics card) instead of its mesh.
//
// The tree's shape is the code (a function per node, its operations, blend styles, shapes and modifiers written out);
// its numbers are not: every transform, size, blend radius, modifier value and outline point is read from a float
// texture (four floats a slot). So dragging a slider or the gumball only changes the numbers, and the program on the
// card is made again only when the tree's shape changes (a part added, an operation or modifier changed). The code is
// the same maths as sdfDistance (core/Sdf.cpp), written again in GLSL; a sampled field (SDFFromObjects) is a 3D texture.
//
// Qt-free: the GL side is GlSdf (src/GlSdf.*), which compiles this code into its ray marcher.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Sdf.h"

namespace dn {

struct ScalarGrid;

struct SdfGlsl {
    // GLSL (version 330) defining `float sdfMap(vec3 p)` (the tree's space) and what it needs. It expects
    // `uniform sampler2D sdfParams;` and, for sampled fields, `uniform sampler3D sdfField0..3;` declared before it.
    std::string code;
    // The slots: four floats each, in the texture's rows of kSdfGlslRow slots.
    std::vector<float> params;
    // Sampled fields, bound as sdfField0.. (at most kSdfGlslFields).
    std::vector<std::shared_ptr<const ScalarGrid>> fields;
    // How far the march may step of the distance it reads: 1 for exact distances, less where modifiers bend space
    // (twist, bend, taper, noise make the distance only roughly right).
    double stepScale = 1;
    // Outline points read per pixel (extrusions and revolves): what makes the march slow.
    int outlinePoints = 0;
};
constexpr int kSdfGlslRow = 1024;
constexpr int kSdfGlslFields = 4;

// The GLSL of a tree; nothing (with `why`) when it cannot be drawn on the card (more sampled fields than it binds, or
// outlines too long to read per pixel, or no visible part).
std::optional<SdfGlsl> sdfGlsl(const SdfTree& t, std::string* why = nullptr);

// What the viewport needs to ray-march an SDF object: its GLSL, the tree's place in the model and the box to march in
// (the tree's space).
struct SdfGpu {
    SdfGlsl glsl;
    ON_Xform toWorld = ON_Xform::IdentityTransformation;
    ON_BoundingBox box;
};
// Made once for each SDF object's geometry (again when it changes); null for anything else, or when its tree cannot be
// drawn on the card (then it is drawn as its mesh).
std::shared_ptr<const SdfGpu> cachedSdfGpu(const std::shared_ptr<const ON_Geometry>& g);

// Whether SDF objects are ray-marched on the card (default on; the environment DNURBS_SDF_GPU=0 turns it off). The
// renderer sets `sdfGpuWorks` false when its program could not be made on this machine.
bool& sdfGpuDisplay();
bool& sdfGpuWorks();
// How many SDF objects the renderer has ray-marched so far (tests and the bench look at it).
long& sdfGpuDrawn();
// "gpu ray-marched" or "mesh" (and why), as get_object says it.
std::string sdfDisplayOf(const ON_Geometry& g);

}  // namespace dn

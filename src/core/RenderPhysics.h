// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-PHYS (docs/commands/render_window.md): the render window's physics, the parts that are not the page's.
// The page (data/render_window/physics.js, Rapier) moves the objects as rigid bodies; what it gives back is, for each
// object that moved, a matrix from where it started to where it is, in the page's frame (metres, Y up). Here: that
// matrix in the model's frame, and the result kept: a copy of each moved object, moved so, on a layer of its own.
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"

namespace dn::render {

// A page matrix (16 numbers, column-major as three.js writes them; rotation and translation only) as a transform of
// the model: M = A^-1 D A, A the model-to-page map (x, y, z) -> (x s, z s, -y s), s metres per model unit.
ON_Xform pageMatrixToModel(const std::array<double, 16>& m, double metersPerUnit);

// The objects that can be selected among `ids`, moved or turned in place by `xf` (the render window's Building tool, one
// group dragged): the ones that did. The caller opens the undo step. A locked or hidden object stays where it is, and a
// cage's captives are left to their cage, as with Move.
std::vector<ObjectId> moveObjects(Document& doc, const std::vector<ObjectId>& ids, const ON_Xform& xf);

struct PhysicsBake {
    std::vector<ObjectId> made;   // the copies, in the order given
    std::vector<ObjectId> hidden; // originals hidden
    int layer = -1;               // the layer they are on
    std::string layerName;
};
// Copies of the objects `moved` (id and its transform in the model) on a new layer `layerName` (empty: "Physics
// result", then "Physics result 2" ...; taken as it is when a layer has that name already), each keeping its name,
// colour, user text and tags; the originals hidden when `hideOriginals`. Call within one undo step. Objects that are
// gone are skipped.
PhysicsBake bakePhysics(Document& doc, const std::vector<std::pair<ObjectId, ON_Xform>>& moved, const std::string& layerName,
                        bool hideOriginals, std::string* why = nullptr);

}  // namespace dn::render

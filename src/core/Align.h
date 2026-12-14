// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Align and Distribute (docs/commands/align.md): moving objects so their extents line up or are evenly
// spaced, measured in a construction plane.

#include <optional>
#include <vector>

#include "core/Document.h"

namespace dn {

enum class AlignMode { Left, Right, Top, Bottom, HorizontalCenters, VerticalCenters, Centers };

// What moves together: each object alone, or with the rest of its outermost group (when they are among
// `ids`).
std::vector<std::vector<ObjectId>> alignUnits(const Document& doc, const std::vector<ObjectId>& ids);

// The extent of objects in the construction plane's coordinates (x along its x axis, y along its y axis).
ON_BoundingBox extentIn(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& cplane);

// The moves (in world coordinates, one per unit) that align the units. `to`: the point to align to; unset:
// the extent of all of them.
std::vector<ON_3dVector> alignMoves(const Document& doc, const std::vector<std::vector<ObjectId>>& units,
                                    const ON_Plane& cplane, AlignMode mode, const std::optional<ON_3dPoint>& to);

// The moves that space the units evenly along the plane's x (alongX) or y axis: the first and last stay;
// `gaps` evens the gaps between them, otherwise the distances between their centres.
std::vector<ON_3dVector> distributeMoves(const Document& doc, const std::vector<std::vector<ObjectId>>& units,
                                         const ON_Plane& cplane, bool alongX, bool gaps);

// Moves each unit by its vector (as one undoable change of the caller's step). Returns how many moved.
std::size_t applyMoves(Document& doc, const std::vector<std::vector<ObjectId>>& units, const std::vector<ON_3dVector>& moves);

}  // namespace dn

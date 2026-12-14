// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Draw order (docs/commands/draw_order.md): which of the things drawn without depth testing (every line in a wireframe
// view; curves, hatches, annotations and points in a flat view) comes out on top. Each object carries a number
// (Object::drawOrder, 0: unset); objects are drawn from the smallest number up, equal numbers in the order they were
// added (their ids).

#include <functional>
#include <vector>

#include "core/Document.h"

namespace dn {

// The document's objects in the order they are drawn: the last one on top.
std::vector<std::reference_wrapper<const Object>> inDrawOrder(const Document& doc);
std::vector<ObjectId> drawOrderIds(const Document& doc);

// Each returns how many of `ids` it moved (undoable through the document).
// Above / below every object, the ones given keeping their order among themselves.
int bringToFront(Document& doc, const std::vector<ObjectId>& ids);
int sendToBack(Document& doc, const std::vector<ObjectId>& ids);
// Each object just over the next object above it (just under the next below it) whose extent seen along `plane`'s
// normal overlaps its own; objects not overlapping it are passed over, and none of `ids` counts as one to pass.
int bringForward(Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane);
int sendBackward(Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane);
// Back to unset (drawn in the order added).
int clearDrawOrder(Document& doc, const std::vector<ObjectId>& ids);

}  // namespace dn

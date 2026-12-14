// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Copy, Cut and Paste (docs/commands/clipboard_and_display.md): objects as bytes for the clipboard (a small
// 3dm file's contents: geometry, layer by name, frame, groups) and back.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// The objects as bytes; empty if none could be written.
std::string objectsToBytes(const Document& doc, const std::vector<ObjectId>& ids);

// Adds the objects in `bytes` to `doc` where they were (not moved): each on the layer of the same name
// (made if the document has none), groups copied together becoming new groups. The new objects' ids
// (empty if the bytes hold none). Undo steps are the caller's.
std::vector<ObjectId> objectsFromBytes(Document& doc, const std::string& bytes);

}  // namespace dn

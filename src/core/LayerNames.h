// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Naming layers on the command line (docs/commands/object_layers.md): a layer's full name ("Parent::Child"), finding a
// layer by what the user typed, and the numbered list the commands show.

#include <string>

#include "core/Document.h"

namespace dn {

// "Parent::Child" for a sublayer, the plain name for a top-level layer.
std::string layerFullName(const Document& doc, int index);

// The layer the text names, case-insensitively: its full name, or a short name only one layer has, or its number in
// layerListing (1 first). -1 when none, with `why` saying so (no such layer, or a short name several layers share).
int findLayer(const Document& doc, const std::string& text, std::string* why = nullptr);

// "Layers: 1 Default, 2 Layer 01, ..." (current one marked with *), for the command line.
std::string layerListing(const Document& doc);

}  // namespace dn

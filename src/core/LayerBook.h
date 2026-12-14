// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// LayerBook (docs/commands/blocks_layers_more.md): a book of page layouts, one page a layer, each with one detail
// showing that layer only (the others hidden in that detail) and the layer's name on the page. Every page has the same
// view of the whole model at the same scale, so turning the pages nothing jumps.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

struct LayerBookOptions {
    bool topLevel = true;           // a page for each top-level layer (its sublayers with it); false: each layer
    std::string view = "Top";       // Top, Front, Right, Perspective ...
    std::string paper = "A4";
    bool landscape = true;
};

// The book's page names start so; running again replaces the pages so named.
inline constexpr const char* kLayerBookPrefix = "LayerBook ";

// The layers that get a page, in layer order: on, with model objects on them (or, top level, on their sublayers).
std::vector<int> layerBookLayers(const Document& doc, bool topLevel);
// The book's pages now in the document.
std::vector<ON_UUID> layerBookPages(const Document& doc);
// Makes the book (inside the caller's undo step): the old book's pages deleted, a page for each layer added. The new
// pages, in order (empty when no layer has objects).
std::vector<ON_UUID> makeLayerBook(Document& doc, const LayerBookOptions& options);

}  // namespace dn

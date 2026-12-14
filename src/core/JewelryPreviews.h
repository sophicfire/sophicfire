// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66A (docs/commands/batch66_jewelry_language.md, "66A"): the jewelry types' and styles' comparison pictures.
//   - One tile: an entry built on one test piece (core/JewelryStyle.h) and drawn as a diagram tile (the house line
//     drawing: faces shaded by which way they face, stones a pale blue-grey), with no names on it (the window writes
//     them; a blind test must not read them), its style_fit, weight and carats.
//   - A sheet: a style on its four test pieces side by side (a type on its own piece, from two sides); each tile is
//     scaled to fill its place, so the 12 mm earrings read as well as the 60 mm bangle (the painting, with Qt, is in
//     src/JewelrySheetPaint.h).
//   - The ready-made pictures: every library entry's sheet, data/jewelry_styles/previews/<id>.png beside <id>.json
//     (style_fit on each piece, weight, carats, the hash of the entry's resolved JSON). The Jewelry window shows these
//     instead of building every ticked entry (tools/jewelry_styles/make_previews.py makes them again; a test fails when an
//     entry's JSON no longer matches its picture's hash).
// Plain C++, no Qt.

#include <atomic>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/JewelryStyle.h"
#include "core/StyleFit.h"

namespace dn::jewelry::previews {

struct Tile {
    bool ok = false;
    std::string why;
    std::string id, name, nameZh, piece;
    Piece built;
    DiagramRequest request;          // one tile, millimetres
    dn::form::FitResult fit;
    Weights weight;
    std::vector<std::string> notes;
    double seconds = 0;
};
// The diagram style the tiles are drawn in (the house style, finer lines, no hidden edges, no ground plate, no text band).
const DiagramStyle& tileStyle();
// An entry (id or name, or written as JSON) built on a test piece; `turned` views it from the other side (a type's second
// tile). A cancel flag stops it between parts.
Tile makeTile(const std::string& entry, const std::string& piece, bool turned = false, const std::atomic<bool>* cancel = nullptr,
              const Where& where = {});
// The request drawing an already built piece.
DiagramRequest requestFor(const Piece& p, bool turned = false);
// The tiles of an entry's sheet: a style's four pieces, a type's piece from two sides.
std::vector<Tile> makeSheet(const std::string& entry, const std::atomic<bool>* cancel = nullptr);

// Every library entry gets a picture.
std::vector<std::string> previewIds();
// The hash of an entry's JSON with its parents laid under it (FNV-1a 64, 16 hex digits); empty, with why, when the id does
// not resolve.
std::string entryHash(const std::string& id, std::string* why = nullptr);

struct PieceFit {
    std::string piece;
    int passed = 0, total = 0;
    std::vector<std::string> misses;  // "centre_rise: 0.2, needs at least 0.4 (0.2 short)"
    double grams = 0, carats = 0;
    int stones = 0;
};
struct Meta {
    std::string id, hash, name, nameZh, kind;
    std::vector<PieceFit> pieces;
    int passed = 0, total = 0;  // over the pieces
    double seconds = 0;
    std::string metal;
};
Meta metaOf(const std::string& id, const std::vector<Tile>& tiles, const std::string& hash);
std::string metaJson(const Meta& m);
bool readMeta(const std::string& text, Meta& out, std::string& why);

// Pixels per sheet unit of the pictures; each tile's size in the composed picture.
constexpr double kPreviewScale = 1.0;
constexpr int kTilePixels = 300;

}  // namespace dn::jewelry::previews

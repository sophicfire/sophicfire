// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65A (docs/commands/batch65_arch_style_quality.md, "65A"): the fixed test masses and the ready-made pictures of the
// architectural styles.
//   - Five test masses every style is judged on: a low house (12 x 9 x 7 m), a slab (30 x 18 x 12 m), a tower
//     (30 x 30 x 80 m), an enclosed plot (40 x 40 m, built over as one two-storey block 6 m high, so a style that wants
//     courts has the room for them) and a curved mass (a batch 59 flow form, 36 x 20 m, 15 m high).
//   - One tile: a style built on one of them as the comparison sheet builds it (Building Rules, simple detail), drawn in
//     the sheet's style with no names on it (the window writes them; a blind test must not read them), with the
//     building's parts kept for check style_fit.
//   - The ready-made pictures: every library style but neutral on the slab, data/arch_styles/previews/<id>.png beside
//     <id>.json (style_fit, how long it took, the hash of the style's resolved JSON). The Architectural style window shows
//     these instead of building every ticked style (tools/arch_styles/make_previews.py makes them again; a test fails
//     when a style's JSON no longer matches its picture's hash).
// Plain C++, no Qt.

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/StyleFit.h"
#include "core/arch/ArchFit.h"

class ON_Geometry;

namespace dn::arch::previews {

// house, slab, tower, plot, curved.
const std::vector<std::string>& massNames();
// "slab, 30 x 18 x 12 m".
std::string massWhat(const std::string& name);
// A test mass in model units (unitsPerMetre model units a metre), its foot at the origin; null with why when the name is
// none of them.
std::shared_ptr<const ON_Geometry> testMass(const std::string& name, double unitsPerMetre, std::string* why = nullptr);

struct Tile {
    bool ok = false;
    std::string why;
    std::string id, name, nameZh;
    DiagramRequest request;          // one tile, in the sheet's style, millimetres
    fit::Building building;          // its parts and the mass
    dn::form::FitResult fit;         // style_fit on it
    std::vector<std::string> notes;
    double seconds = 0;              // building it (not drawing)
};
// A style (an id, a name or a mix as the sheet reads them) built on a test mass in a millimetre model. `titled`: the
// style's names under the tile (the window's pictures leave them out). A cancel flag stops it between its stages (and
// inside the geometry kernel where it looks).
// Card 65C: `typology` keep or regroup (StyleSheet.h).
Tile makeTile(const std::string& style, const std::string& mass, const std::string& detail = "simple", bool titled = false,
              const std::atomic<bool>* cancel = nullptr, const std::string& typology = "keep");
// The same on masses given (model units: unitsPerMetre a metre).
Tile makeTileOn(const std::string& style, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double unitsPerMetre,
                const std::string& detail = "simple", bool titled = false, const std::atomic<bool>* cancel = nullptr, const std::string& typology = "keep");

// The styles that get a picture: every library style but neutral.
std::vector<std::string> previewIds();
// The hash of a style's JSON with its parents laid under it (FNV-1a 64, 16 hex digits); empty, with why, when the id does
// not resolve.
std::string styleHash(const std::string& id, std::string* why = nullptr);

struct Meta {
    std::string id, hash, name, nameZh, mass = "slab";
    int passed = 0, total = 0;
    std::vector<std::string> misses;  // "wall_beyond_mass: 0, needs at least 1 (1 short)"
    std::string fit;
    double seconds = 0;
    bool made = false;
    std::string why;
};
Meta metaOf(const Tile& t, const std::string& hash);
std::string metaJson(const Meta& m);
bool readMeta(const std::string& text, Meta& out, std::string& why);

// Pixels per sheet unit of the pictures.
constexpr double kPreviewScale = 1.5;

}  // namespace dn::arch::previews

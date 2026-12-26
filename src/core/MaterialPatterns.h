// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card UVMAT, batch 2 (docs/commands/uv_materials_export.md): the patterns the built-in materials draw by formula
// (bricks, boards, tiles, stone, wood grain, speckles, stripes ...) as images, so that an export can carry them. The
// render window draws them in a canvas (data/render_window/materials.js: `textures` and `T`); this is the same drawing
// in C++, each pattern at the same real size: same formulas, same seeds, the same recipe for each material's name. The
// two are kept in step by hand: a recipe changed there is changed here.
//
// No Qt.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dn::matlib {

// An image of 1 (grey), 3 (RGB) or 4 (RGBA) bytes a pixel, rows from the top.
struct PatternImage {
    int width = 0, height = 0, channels = 0;
    std::vector<std::uint8_t> data;
    bool empty() const { return width <= 0 || height <= 0; }
};
struct Pattern {
    std::string key;         // the drawing's name ("brick", "grid:claytile"): materials of one drawing share it
    PatternImage map;        // colour: grey, tinted by the object's colour (bricks), or colours of its own (rust, terrazzo)
    PatternImage roughness;  // grey: multiplies the material's roughness
    PatternImage alpha;      // grey: white solid, black a hole (perforated metal, expanded mesh)
    double w = 0, h = 0;     // metres one image covers
    // The colour image has colours of its own (rust, patina, terrazzo, grass): under the colour the material itself gives
    // an object it shows as it is (a white base); a colour the user changed tints it.
    bool ownColours = false;
    bool any() const { return !map.empty() || !roughness.empty() || !alpha.empty(); }
};
// The pattern of the built-in material `presetId` ("red brick"; any case), drawn now; none: any() false.
Pattern drawPattern(const std::string& presetId);
// A PNG of the image (deflated).
std::string patternPng(const PatternImage& im);

// The same as files, drawn once a run and kept in the temporary folder (sophicfire_patterns_1): what an exporter copies.
struct PatternFiles {
    std::string map;              // with `cutout`: white with the holes in its alpha
    std::string roughnessMap;     // grey
    std::string roughnessPacked;  // the same in the green channel with blue 255: the form glTF reads beside a metal value
    bool cutout = false;
    bool ownColours = false;  // see Pattern
    double w = 1, h = 1;
    bool any() const { return !map.empty() || !roughnessMap.empty(); }
};
PatternFiles patternFiles(const std::string& presetId);
// The colour image with a colour worked into it (the image times the colour, as a renderer multiplies them), for a format
// whose materials cannot tint an image (.mtl): a file of its own for each colour, drawn once. r, g, b: sRGB 0..255.
// Empty: the material has no colour image.
std::string patternFileTinted(const std::string& presetId, int r, int g, int b);
// The names of the built-in materials that draw a pattern.
std::vector<std::string> patternPresets();

}  // namespace dn::matlib

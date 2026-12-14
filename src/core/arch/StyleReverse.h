// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49F (docs/commands/arch_styles.md §12): a style read back from a facade. A front picture of a facade (a straight
// elevation: our own drawing or rendering, or the user's photo set square) is read for its openings; the openings give
// the storeys and bays (rows and columns), the window-to-wall ratio, the windows' shape and kind, the axis; 48B's
// proportion analysis names the ratios they follow. Those numbers find the nearest styles and become a style of its own
// (its parent the nearest), ready to keep in the document. The image itself is never kept or written.
// Plain C++, no Qt: the app hands over the pixels.

#include <string>
#include <vector>

#include "core/Proportion.h"
#include "core/arch/ArchStyle.h"

namespace dn::arch::style {

struct Raster {
    int w = 0, h = 0;
    std::vector<unsigned char> rgb;  // w * h * 3, rows from the top
};

struct FacadeOptions {
    int box[4] = {-1, -1, -1, -1};  // the wall in pixels (x0, y0, x1, y1 from the top left); -1: found (what differs from the
                                    // background, the roof above taken off)
    double metresPerPixel = 0;      // the scale, if known
    double height = 0;              // or the wall's height in metres
    double width = 0;               // or its width in metres
    int storeys = 0;                // or how many storeys it has (with a typical storey of 3.2 m); none: guessed from rows
};

struct FacadeRead {
    bool ok = false;
    std::string why;
    int wall[4] = {0, 0, 0, 0};      // pixels
    int roofTop = -1;                // the highest row of the roof above the wall (-1: none seen)
    bool roofNarrows = false;        // the outline narrows upward above the wall (a pitched roof's end)
    std::vector<proportion::Rect> openings;  // pixels, y down
    double metresPerPixel = 0;
    std::string scaleFrom;           // "given", "height", "width", "storeys", "guess"
    proportion::Layout layout;       // metres, y up, x from the wall's left
    std::vector<std::string> notes;
};
FacadeRead readFacade(const Raster& image, const FacadeOptions& o);

// The numbers a facade layout (metres; openings as kind "opening", the wall as "outline") gives.
struct Measured {
    int storeys = 0, bays = 0, rows = 0, columns = 0;
    double storey = 0, ground = 0, bay = 0;   // metres
    double windowRatio = 0, windowShape = 0;  // openings over the wall; a typical opening's height over its width
    std::string window;                       // punched, french, ribbon, curtain
    bool symmetric = false, verticalAlign = false, tallGround = false;
    std::string roof;                         // "", "pitched" (the image shows one), or a type from the words
    std::vector<std::string> ratios;          // 48B: proportion systems the openings and the wall follow
    std::vector<std::string> notes;
};
Measured measure(const proportion::Layout& layout, bool roofNarrows = false);

struct ReverseResult {
    Measured m;
    Json style;                                      // its own style (parent: the nearest), checked
    std::vector<std::pair<std::string, std::string>> nearest;  // id, why (closest first)
    std::string report;
};
// The style from the numbers; `words` add what the picture cannot say ("pitched roof, red brick", or styles it looks
// like); `id` names it (default "from-image").
bool styleFromFacade(const Measured& m, const std::string& words, const std::string& id, ReverseResult& out, std::string& why);

}  // namespace dn::arch::style

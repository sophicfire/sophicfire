// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61D (docs/commands/batch61_form_styles.md "61D" item 3): a form language read back from a reference picture of a
// product or a sculpture (one view on a plain background: a photo, a rendering, a drawing). What the picture gives is
// measured; what it cannot give is said, never made up:
//   - relations: the outline's two sides (the third from a second view, depth= or the AI's reading, else a GUESS said
//     so), upright or lying, mirror symmetry of the outline;
//   - masses: the base (box-like, blob-like; a cylinder seen side-on cannot be told from a box), through holes (the
//     background seen through the object), a taper toward one end;
//   - details: the outline's corners (round or chamfered, their radii as shares of the smaller side, how many sizes:
//     the fillet tiers seen on the outline; edges facing the camera are not read), long thin dark lines across the
//     object (split lines: their number and spacing, the seam density);
//   - the rough order of operations, in the modeling-logic order (docs/commands/ai_modeling_logic.md): relations ->
//     masses -> details -> commands, as a form language (sequence.ops) with the nearest library language as its parent,
//     and as a storyboard draft (card 39X2) whose lines are drawn on the picture.
// The AI may give its own readings (read=): they win over the picture's and are marked so. Plain C++, no Qt.

#include <array>
#include <string>
#include <vector>

#include "core/FormStyle.h"

namespace dn::form::reverse {

using Json = dn::json::Value;

struct Raster {
    int w = 0, h = 0;
    std::vector<unsigned char> rgb;  // w * h * 3, rows from the top
};

struct Options {
    int box[4] = {-1, -1, -1, -1};  // the object in pixels (x0, y0, x1, y1); -1: what differs from the background
    Raster side;                    // a second view at right angles (optional): its width gives the third side
    double depth = 0;               // or the third side as a share of the picture's smaller side
    std::string view = "front";     // front, side, top, three-quarter (how the picture looks at it: said back)
    Json read = Json::object();     // the AI's own readings: proportion [a, b, c], base, upright, holes, fillet_tiers,
                                    // radii [..], seams, seam_axis, taper, symmetry, order [..]
    std::string id;                 // the language's id (default "from-image")
    std::string name;               // its name (default "Read from <file>")
    std::string file;               // the picture's file name (said back)
};

struct Read {
    bool ok = false;
    std::string why;
    int box[4] = {0, 0, 0, 0};
    int width = 0, height = 0;           // the object's box in pixels
    double fill = 0, convexFill = 0;     // object pixels over its box, over its convex hull
    double proportion[3] = {1, 1, 1};    // longest first, the shortest 1
    std::string depthFrom;               // "second view", "depth=", "your reading", "GUESS"
    bool upright = false;
    bool mirror = false;
    std::string base;                    // box, blob, any
    int holes = 0;
    std::vector<std::array<int, 4>> holeBoxes;
    double holeShare = 0;                // the biggest hole's width over the smaller side
    struct Corner {
        std::string kind;                // round, chamfer, sharp, soft (no corner: the outline is curved through)
        double size = 0;                 // radius or chamfer leg, a share of the smaller side
    };
    std::array<Corner, 4> corners;       // top-left, top-right, bottom-right, bottom-left
    std::vector<double> tierSizes;       // the fillet sizes seen, biggest first (each 20 % or more apart)
    int filletTiers = 0;
    int chamfers = 0;
    struct Seam {
        bool horizontal = true;
        double at = 0;                   // where across the object, 0..1 (top or left = 0)
        int pixel = 0;
    };
    std::vector<Seam> seams;
    std::string seamDensity = "none";    // none, sparse, medium, dense
    double endTaper = 1;                 // the narrow end's thickness over the wide end's (1: no taper)
    bool taperAtStart = false;           // the narrow end is the left / top one
    std::vector<std::string> could, couldNot, given;  // honesty: what was read, what was not, what the AI gave
    std::vector<std::string> order;      // the rough order of operations, by level
};

Read readImage(const Raster& image, const Options& options);

struct Result {
    Json style;                                          // the language (its parent the nearest)
    std::vector<std::pair<std::string, std::string>> nearest;  // id, why
    Json board;                                          // a storyboard draft (storyboard op=write board=...)
    std::string text;                                    // the answer
};
// The language the reading says; false with why when nothing was read.
bool languageFromRead(const Read& r, const Options& options, Result& out, std::string& why);

}  // namespace dn::form::reverse

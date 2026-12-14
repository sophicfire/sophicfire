// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65D (docs/commands/batch65_arch_style_quality.md "65D"): a material drawn on a face of a diagram, light lines in
// the face's own plane clipped to the face (brick by its bond, stone joints, timber battens and boards, fair-faced
// concrete's formwork grid and tie holes, tiles, standing seams, glass). The diagram engine (Diagram.cpp) records a
// HatchRaw for each planar face whose object has a material and calls hatchItems once the drawing's scale is known, so
// lines that would come closer than the style's gap are thinned (every n-th course), fade with the face's distance and
// never lay more ink than the style's cover: a small tile does not go grey. Internal to the diagram engine.

#include <string>
#include <vector>

#include "core/Diagram.h"

namespace dn::diagram_detail {

struct HatchRaw {
    size_t after = 0;                 // the index of its face's fill among the tile's raw items
    const DiagramPattern* pattern = nullptr;
    std::string variant;
    std::vector<std::vector<ON_2dPoint>> rings;  // the face as drawn (model units, y down)
    int source = -1;                  // the step's object
    double metre = 1;                 // model units a metre
    // The face's plane: a point at (a, b) of it (model units along its u, v axes) is drawn at q0 + a pu + b pv.
    ON_2dPoint q0;
    ON_2dVector pu, pv;
    double a0 = 0, a1 = 0, b0 = 0, b1 = 0;  // its extent (model units)
    bool wall = false;                // upright (u level, v up); else a roof or a floor (v up or down the slope)
    double nz = 0;                    // the face's normal's z (towards the eye): a wall's materials stay off its top,
                                      // tiles and seams off the walls
    double depth = 0;
};

// The lines (and tie holes) of one face, in model units (y down), as items to place with the tile's scale `s` (drawing
// units per model unit). `far` 0 (nearest face) to 1 (furthest). `segments` counts every segment drawn in the tile so
// far (a tile stops hatching at a limit).
std::vector<DiagramItem> hatchItems(const HatchRaw& h, const DiagramStyle& st, double s, double far, size_t& segments);

// The pattern's drawing as the viewport's shader knows it (GlShaded): 0 none, 1 brick, 2 stone, 3 battens, 4 boards,
// 5 concrete, 6 tile, 7 seam, 8 glass; and its variant (brick: 0 stretcher, 1 flemish, 2 english, 3 stack, 4 wapan;
// stone: 0 ashlar, 1 layered; battens and boards: 0 upright, 1 level; concrete: 0 formwork with tie holes, 1 board).
// Card 66C: 9 a jewelry finish (0 polished, 1 matte, 2 hammered, 3 brushed, 4 sandblast, 5 oxidised).
int patternCode(const DiagramMaterialMatch& m, int* variant = nullptr);

}  // namespace dn::diagram_detail

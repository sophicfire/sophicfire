// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card N-C of docs/commands/node_editor_gh.md (补节点): flat pieces laid out on sheets for cutting. Each piece is given as
// points in its own plane (x, y); it may be turned so its smallest enclosing rectangle lies square, then the pieces go
// in rows, left to right, in the order given, `spacing` apart and from the sheet's edges; a row that would pass the
// sheet's width starts a new row, a row that would pass its height starts a new sheet (sheets side by side). Our own
// plain shelf packing.

#include <vector>

#include "opennurbs.h"

namespace dn {

struct LayoutSettings {
    double spacing = 5;      // between pieces, and from the sheet's edges
    double sheetWidth = 0;   // 0: about square for all the pieces
    double sheetHeight = 0;  // 0: one sheet as high as it needs
    bool turn = true;        // each piece turned to its smallest enclosing rectangle (lying long side along x)
};

struct LayoutPlace {
    double angle = 0;         // the turn, radians, about the piece's own origin
    ON_2dVector move;         // then moved by this (sheet's place included)
    int sheet = 0;
    ON_2dPoint centre;        // the middle of the piece's rectangle where it now is
    double width = 0, height = 0;
    bool tooBig = false;      // wider or higher than the sheet: on a row of its own all the same
};

struct LayoutResult {
    std::vector<LayoutPlace> places;
    std::vector<ON_BoundingBox> sheets;  // each sheet's rectangle (z 0)
};

// The smallest-area rectangle round the points: the turn (radians) that lays it square.
double squareTurn(const std::vector<ON_2dPoint>& pts);

LayoutResult layoutFlat(const std::vector<std::vector<ON_2dPoint>>& pieces, const LayoutSettings& s);

}  // namespace dn

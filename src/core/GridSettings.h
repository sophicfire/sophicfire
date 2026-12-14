// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Grid settings and the snapping switches (docs/commands/grid_snap.md), as commands read and change them; the grid's
// arithmetic and its place in the 3dm are in core/GridSnap.h.

namespace dn {

// One viewport's grid (card decision 2: every 1, a thick line every 10, 100 out from the middle, snaps every 1).
struct GridSettings {
    bool showGrid = true;     // the grid lines
    bool showAxes = true;     // the construction plane's red and green axes
    bool showWorldAxes = true;  // card 58F: the world axes icon in the lower left corner
    double spacing = 1;       // between grid lines
    int majorEvery = 10;      // a thick line every this many lines
    double extents = 100;     // how far the grid goes out from the middle, each way
    double snapSpacing = 1;   // Grid Snap's step
    bool operator==(const GridSettings& o) const
    {
        return showGrid == o.showGrid && showAxes == o.showAxes && showWorldAxes == o.showWorldAxes && spacing == o.spacing && majorEvery == o.majorEvery &&
               extents == o.extents && snapSpacing == o.snapSpacing;
    }
    bool operator!=(const GridSettings& o) const { return !(*this == o); }
};

// The settings made sensible: spacings > 0, a thick line every 1 or more lines, extents at least one spacing and no
// more than 5000 lines each way.
GridSettings saneGrid(GridSettings g);

// Everything a command may read or change about the grid and the snapping switches (the window keeps them: the grid
// per viewport and in the file, the switches on this Mac).
struct GridSnapState {
    GridSettings grid;              // the active viewport's
    bool gridSnap = false;          // status bar "Grid Snap", F9
    bool ortho = false;             // status bar "Ortho", F8
    double orthoAngle = 90;         // Ortho's angle step, degrees
    double rotateIncrement = 15;    // the arrow keys' turn of a Perspective view, degrees
    bool page = false;              // the active viewport is a page layout (no grid; its own snap step, in its units)
    double pageSnap = 1;            // Grid Snap's step on pages
};

}  // namespace dn

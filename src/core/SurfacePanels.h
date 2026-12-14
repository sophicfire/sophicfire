// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 34B (docs/commands/ai_freeform.md): a surface divided into building panels, with the numbers a facade needs.
// The grid follows the surface's length both ways (cells of about equal size, not equal parameter steps); each cell is
// a curved quad (the surface's own patch), a flat quad (its corners moved onto the plane that fits them best: the
// planar-quad approximation) or two flat triangles. A joint (gap) is left between neighbours. Each panel's warp (how far
// its corners are from one plane), size, area and its flat cut size are measured, and panels the same within a
// tolerance are counted as one type. Used by the Panelize command, the panel.panelize node and intent op=panelize.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class PanelMode { Quad, PlanarQuad, Triangle };
const char* panelModeName(PanelMode m);

struct PanelizeOptions {
    PanelMode mode = PanelMode::Quad;
    int uCount = 0, vCount = 0;  // cells each way; 0: from the sizes
    double size = 0;             // the panel's side wanted (both ways) when the counts are not given
    double minSize = 0, maxSize = 0;  // the range the panels' sides should keep to (0: no limit)
    double gap = 0;              // the joint between neighbouring panels
    double typeTolerance = 0;    // panels whose sides and diagonals match within this are one type (0: chosen)
    int maxPanels = 20000;       // refused above this
};

struct PanelInfo {
    std::vector<ON_3dPoint> corners;  // on the surface, before the joint (3 or 4, round the panel)
    double warp = 0;       // the farthest corner from the plane that fits them best (0 for triangles)
    double minSide = 0, maxSide = 0, area = 0;
    double cutWidth = 0, cutHeight = 0;  // the smallest rectangle the flat panel (with its joint) is cut from
    double offSurface = 0;  // flat panels: how far the flat panel's corners are from the surface
    int type = 0;
    int row = 0, column = 0;  // the cell (u index, v index)
};

struct PanelizeResult {
    std::string error;  // empty when made
    std::vector<std::string> notes;
    int uCount = 0, vCount = 0;
    std::vector<PanelInfo> panels;
    std::vector<std::unique_ptr<ON_Brep>> breps;  // one per panel, with the joint left
    double minSide = 0, maxSide = 0, minArea = 0, maxArea = 0, maxWarp = 0, meanWarp = 0, maxOffSurface = 0;
    double minCut[2] = {0, 0}, maxCut[2] = {0, 0};
    int types = 0;
    double typeTolerance = 0;
    // PlanarQuad: the corners were moved so every quad is flat and neighbours share corners (planarizePanels); the most
    // a corner moved off the surface.
    bool sharedCorners = false;
    double planarizeMove = 0;
};

// The panels of one face (its whole surface; a trimmed face's trims are not followed: noted).
PanelizeResult panelize(const ON_BrepFace& face, const PanelizeOptions& o, double tol);

// One line per number, for the command's message and intent's answer (lengths with `unit` after them).
std::vector<std::string> panelizeSummary(const PanelizeResult& r, const std::string& unit);

// The smallest rectangle round flat points (in their own plane): width >= height.
void smallestRectangle(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane, double& width, double& height);

}  // namespace dn

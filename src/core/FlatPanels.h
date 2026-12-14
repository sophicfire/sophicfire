// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FlatPanels (docs/commands/flat_panels.md): a curved surface, polysurface or SubD covered with flat four-sided panels of
// only a few shapes. Every panel of a type is exactly the same piece, only turned and moved; what the piece does not fit
// is taken up by the gaps between panels. The method is the user's own Panelizer project's, written again here.
//
// How it works: the object as four-sided patches (FlatPanelBase), each divided evenly along itself with the same count on
// a shared edge (FlatPanelGrid); then the cells' shapes grouped into a few, one flat piece put in each cell and all of
// them moved and turned together until the gaps are as even as they can be (flatPanels).

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct FlatPanelOptions {
    double size = 0;       // a panel's side (0: worked out from the area)
    int u = 0, v = 0;      // cells each way, for an object of one patch (0: from the size)
    int types = 8;         // how many shapes at most
    double gap = -1;       // the least gap wanted (below 0: a twentieth of the size)
    double thickness = 0;  // 0: sheets
    int maxPanels = 20000;
};

// The object as four-sided patches, with the sides that meet known.
struct FlatPanelBase {
    struct Patch {
        std::function<ON_3dPoint(double, double)> at;  // s, t in 0..1
        std::array<int, 4> side{};       // the sides t = 0, s = 1, t = 1, s = 0 (numbers shared by patches that meet)
        std::array<bool, 4> back{};      // that side runs against its own direction (s or t growing)
        bool flip = false;               // the outside is on the side opposite to d/ds x d/dt
        // A trimmed face: the part of the patch that is there, as loops in a flat drawing of it (`flat`), about to scale.
        std::function<ON_2dPoint(double, double)> flat;
        std::function<ON_3dPoint(const ON_2dPoint&)> fromFlat;
        std::vector<std::vector<ON_2dPoint>> loops;  // the first is the outline when `outline`, the rest holes
        bool outline = false;
    };
    std::vector<Patch> patches;
    int sides = 0;
    double area = 0, diagonal = 0;
    int smallest = 1;  // the fewest panels its own lines allow (a SubD's net, a polysurface's faces)
    std::shared_ptr<const ON_Geometry> source;
    bool empty() const { return patches.empty(); }
};
FlatPanelBase flatPanelBase(const std::shared_ptr<const ON_Geometry>& g, double tol, std::string* why = nullptr);

double flatPanelSize(const FlatPanelBase& b, const FlatPanelOptions& o);  // what size 0 stands for
double flatPanelGap(const FlatPanelBase& b, const FlatPanelOptions& o);   // what a gap below 0 stands for

struct FlatPanelType {
    std::array<ON_2dPoint, 4> outline;  // anticlockwise seen from outside, about its middle
    int count = 0;
    std::array<double, 4> side{};
    double width = 0, height = 0, area = 0;  // the smallest rectangle it is cut from
};
struct FlatPanel {
    int type = 0;
    std::array<ON_3dPoint, 4> corner;  // in the order of its type's outline
    ON_3dVector normal;                // outwards
    double gapLeast = 0, gapMost = 0;  // of its joints (both 0: it has none)
    double step = 0;                   // the most a neighbour's edge stands above or below its own
    double off = 0;                    // the farthest corner from its place in the cell
    std::array<int, 4> node{{-1, -1, -1, -1}};  // the grid's crossing each corner belongs to (FlatPanelResult::nodes)
};
// A cell that is not whole (cut by a trimmed edge, or three-sided at a pole): a flat piece of its own.
struct FlatPanelEdgePiece {
    ON_Plane plane;  // its z outwards
    std::vector<std::vector<ON_2dPoint>> loops;  // in the plane; the outline anticlockwise, then holes
    double area = 0;
    std::vector<std::vector<ON_2dPoint>> cell;  // its place before the gap was taken off (the first piece of a place only)
};
struct FlatPanelResult {
    std::string error;
    std::vector<FlatPanelType> types;  // the most used first
    std::vector<FlatPanel> panels;
    std::vector<FlatPanelEdgePiece> pieces;
    int u = 0, v = 0;       // the cells each way, for an object of one patch
    double size = 0;        // the cells' mean side
    double gap = 0;         // the least gap asked
    double goal = 0;        // the gap the cells' places leave
    std::vector<ON_3dPoint> nodes;  // the grid's crossings, on the object
    double gapLeast = 0, gapMiddle = 0, gapMost = 0;
    int joints = 0, tight = 0;  // joints between panels; those under the gap asked
    double stepMost = 0, offMost = 0;
    int leftOut = 0;        // cells too small or too crooked for any panel
    bool empty() const { return panels.empty() && pieces.empty(); }
};
FlatPanelResult flatPanels(const FlatPanelBase& b, const FlatPanelOptions& o);

// The panel (or edge piece) as an object: a flat surface, or a solid `thickness` deep behind its face.
std::unique_ptr<ON_Brep> flatPanelBrep(const FlatPanel& p, double thickness);
std::unique_ptr<ON_Brep> flatPanelBrep(const FlatPanelEdgePiece& p, double thickness, double tol);

// Colours: a type's own; by gap: red under the least gap, then pale to dark blue as the widest joint grows.
ON_Color flatPanelTypeColor(int type);
ON_Color flatPanelGapColor(const FlatPanel& p, const FlatPanelResult& r);
std::string flatPanelTypeName(int type);  // T01, T02 ...

}  // namespace dn

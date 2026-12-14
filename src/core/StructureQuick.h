// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52D (docs/commands/batch52_structure.md, "52D"): quick numbers for a structure StructureLayout drew. Empirical
// ranges for a concept, not a design: to be confirmed by a structural engineer.
//
//   - What to leave: each system's "quick.zone" (data/struct_systems) names the sizes of its material that give the room
//     the structure takes (a truss's depth, a shell's thickness and its thickened edge, a gridshell member's depth, a
//     frame's beam under each floor); each is worked out from the form (span, cantilever, rise, or the bay) as the
//     middle of the system's range (a gridshell member by its curvature), with the range, and said as "leave about".
//   - Checks against the common ranges ("quick.checks", defaults in data/struct_layout/layouts.json "quick"): the
//     cantilever ratio (and length), the support spacing, the span, the rise/span of shells and arches (too flat: large
//     thrust), the grid size (too dense or too sparse), the longest piece between joints (transport and erection), the
//     longest skin bracket. Outside a range is red, saying by how much, with a line of advice.
//   - Panel flatness (gridshells, glass skins): from the panels' warp StructureLayout measured, how many are flat, within
//     cold-bent glass, beyond it; the largest warp; what to do (triangles, a planar-quad grid, or accept cold bending).
//   - The card (card(): the diagram grammar of 51B's schedule card, a DiagramTile for 51D's live diagram views; a sheet
//     of several side by side for PNG, SVG, PDF).
//
// Everything in metres and millimetres whatever the model's units. The numbers are kept on the run's summary dot
// (user text struct.quick, JSON) so the card can be drawn from the document without laying the structure out again.

#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/StructureLayout.h"
#include "core/arch/Schedule.h"
#include "core/nodes/Json.h"

namespace dn::structure {

struct QuickSize {
    std::string name, nameZh;   // "Truss depth"
    std::string what, whatZh;   // "the trusses' depth (ceiling to roof)"
    std::string rule, ruleZh;   // "1/10–1/15 of the span", "跨度的 1/10～1/15"
    double mm = 0;              // the value taken
    double loMm = 0, hiMm = 0;  // the common range
    double drawnMm = -1;        // drawn smaller than the rule (kept to a share of the grid spacing); -1: as the rule
    bool zone = false;          // part of what to leave
};

struct QuickCheck {
    std::string id;             // "cantilever_ratio", "support_spacing_m", "span_m", "rise_span", "panel_m", "member_m" ...
    std::string label, labelZh;
    std::string unit;           // "", "m"
    double value = 0;
    std::optional<double> lo, hi;  // the common range
    bool ok = true;
    double over = 0;            // past hi (> 0) or short of lo (< 0), in the check's unit
    std::string text, textZh;   // "Cantilever ratio 0.42: 0.12 over the common 0.30 (+40%)"
    std::string advice, adviceZh;
    // Card 77K: where the range comes from, in our own words (a public rule of thumb or a public mechanical relation;
    // data/struct_layout/layouts.json quick.basis, a system's own quick.basis first).
    std::string basis, basisZh;
};

struct QuickPanels {
    bool applies = false;
    std::string kind;           // "glass", "cladding", "membrane"
    int panels = 0, flat = 0, coldBent = 0, beyond = 0;
    double maxWarpMm = 0, maxWarpShare = 0;  // the largest warp, and the largest warp over a diagonal
    double coldBentShare = 0.012, coldBentMm = 50, flatShare = 0.005;
    std::string adviceKey;      // "flat", "cold_bent", "beyond", "membrane"
    std::string advice, adviceZh;
};

struct Quick {
    std::string system, name, nameZh, material, grid, gridName, gridNameZh;
    double spacingM = 0;
    std::vector<QuickSize> sizes;  // what to leave first
    std::vector<QuickCheck> checks;
    int failing = 0;
    QuickPanels panels;
    double lengthM = 0, longestPieceM = 0, shellMm = 0;
    int members = 0, nodes = 0, longPieces = 0;
    std::vector<std::string> notes, notesZh;
    const QuickSize* zone() const;  // the first of what to leave (none: nothing to say)
};

// The quick numbers of a layout (StructureLayout's result).
Quick quick(const LayoutResult& r);

// Card 59F (docs/commands/batch59_curved_architecture.md, "59F"): the panel flatness rule for others (Building Rules'
// curtain walls): the limits (data/struct_layout/layouts.json quick.flatness), a panel's warp (its corners' largest
// distance from their mean plane) and diagonal, and its kind: 0 flat, 1 within cold-bent glass, 2 beyond (a curved or
// folded panel). Lengths in model units, mpu metres per model unit.
// Card 77K: cold-bent glass is judged panel by panel. A panel twisted by lifting one corner w out of plane carries a
// bending stress of about E·t·w / (2(1+ν)·a·b) (thin-plate twisting; a·b taken as diagonal²/2), so the warp allowed is
// the one that keeps that stress at a low long-term value (stressMpa) for a ply of the thickness such a panel usually has
// (by its diagonal); and no more than coldBentShare of the diagonal, which the frame and the seals follow. coldBentMm is
// no longer a fixed limit: quick() and setPanels() put there the limit of the largest panel, to say it.
struct Flatness {
    double flatShare = 0.005, coldBentShare = 0.0125, coldBentMm = 50;
    double stressMpa = 10, modulusMpa = 70000, poisson = 0.22;
};
Flatness flatness();
// The warp (mm) cold bending allows a panel with this diagonal (metres): the stress limit and the share, the smaller.
double coldBentLimitMm(double diagonalM, const Flatness& f);
// The ply thickness (mm) taken for a panel of this diagonal (metres): 6 under 1.5 m, 8 under 2.5 m, 10 under 3.5 m, 12.
double coldBentPlyMm(double diagonalM);
double panelWarp(const std::vector<ON_3dPoint>& corners, double& diagonal);
int panelKind(double warp, double diagonal, double mpu, const Flatness& f);
// The panels of a quick card set from someone else's count (a curtain wall's panels instead of the structure's skin
// grid): kind "glass", the counts, the largest warp; the advice by the data's flat_advice.
void setPanels(Quick& q, int panels, int flat, int coldBent, int beyond, double maxWarpMm, double maxWarpShare);

json::Value quickJson(const Quick& q);
std::optional<Quick> quickFromJson(const json::Value& v);

// "450 mm", "2.4 m".
std::string depthText(double mm);
// The report's section (after the layout's): what to leave, the checks, the panels; the concept line is the layout's.
std::string quickReport(const Quick& q, bool zh);
// One line: "leave about 450 mm; 2 checks out of the common range".
std::string quickLine(const Quick& q, bool zh);

// ---- the card (51D's entry point, like arch::schedule::card)
struct QuickCardOptions {
    double width = 300;
    bool zh = false;
    bool panel = false;  // drawn in a panel: no title band
    std::string title;   // the band's title (default "STRUCTURE · QUICK NUMBERS")
};
arch::schedule::CardLayout card(const Quick& q, const DiagramStyle& style, const QuickCardOptions& o);
// Several cards side by side on one sheet (for SVG, PNG, PDF), the same height.
DiagramSheet cardSheet(const std::vector<Quick>& qs, const DiagramStyle& style, const QuickCardOptions& o);
// The style for a dark background (paper, ink and greys turned over; red kept).
DiagramStyle darkCardStyle(const DiagramStyle& light);

}  // namespace dn::structure

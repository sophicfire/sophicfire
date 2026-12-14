// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52E (docs/commands/batch52_structure.md, "52E"): the structure drawn in the user's diagram grammar. Concept only,
// to be confirmed by a structural engineer.
//
// The form is drawn by the diagram engine (core/Diagram.h: white and grey faces, black outlines) and the structure over
// it: primary members thick, secondary thin, supports as small solid triangles, the force flow as lines in two colours
// (compression and tension, the style's own, never the grammar's red), the curvature regions of 52A and the deviation of
// 52B as tints laid over the faces they cover, the deviation zones outlined and their largest values marked once each.
// Members behind the form are a faint grey hairline, never black dashes (black dashes are the step before in the
// grammar); the engine's own hidden edges are not drawn either.
//
// Kinds: "steps" (form -> supports -> force flow -> primary -> secondary -> skin, each step's new part red as the
// grammar's "this step", with 52D's quick-number card beside them), "axon", "section", "plan" (one tile, everything in
// ink) and "views" (the three side by side).
//
// The force flow is 52B's found form read as lines: on a compression form, the lines of steepest descent of the
// compression-only surface (how the load runs down to the supports, arrows at the supports); on a saddle compared with a
// tension net, its two families of principal directions: the arching one (curving down) in compression, the hanging one
// (curving up) in tension. Traced in plan over the net (the found form keeps every point's plan place) and drawn on the
// design form.
//
// The look is data: data/diagram_styles/structure/<style id>.json (built in), keyed by the diagram style it goes with.

#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/StructureFunicular.h"
#include "core/StructureLayout.h"
#include "core/StructureQuick.h"
#include "core/StructureSuggest.h"

namespace dn::structure {

// ---- the look (data/diagram_styles/structure/lineage.json)
struct StructureDrawStyle {
    DiagramLine primary, secondary, edge, support, cantilever, bracket, behind;
    DiagramColor stepColor;          // this step's members (the grammar's red)
    double triangle = 6, triangleSpacing = 26;  // support triangles: side, spacing along a line support (drawing units)
    DiagramLine supportLine;
    DiagramColor compression, tension;
    double flowWidth = 1, flowOpacity = 0.95, flowSpacing = 0.055, flowArrow = 4.5;  // spacing: of the form's plan size
    struct Tint {
        DiagramColor color;
        double opacity = 0.6;
        std::string label, labelZh;
    };
    Tint regions[kCurvKinds];
    double deviationOpacity = 0.85;
    DiagramLine zone;
    double markSize = 9;
    DiagramLine cut, foundCut;       // the section: the form's cut, the compression-only line
    double cutDot = 2.4;             // a member cut by the section: a dot this radius
    DiagramColor skin;
    double skinOpacity = 0.55;
    double legendSize = 8.5, legendSwatch = 12, bandExtra = 14;
    struct Step {
        std::string key, title, captionHint;
    };
    std::vector<Step> steps;         // the step titles ("FORM  形态" ...)
    std::string sourceText;
};
const StructureDrawStyle& structureDrawStyle(const DiagramStyle& style);
std::optional<StructureDrawStyle> parseStructureDrawStyle(const std::string& json, const DiagramStyle& style, std::string* why = nullptr);

// ---- the force flow
struct ForceLine {
    std::vector<ON_3dPoint> points;  // on the design form, top to support for a compression line
    bool tension = false;
    bool reachesSupport = false;  // runs into a support or off the form's edge (an arrow is drawn there)
};
// Lines `spacing` apart (model units; 0: the style's share of the plan size). Empty when the funicular run failed.
std::vector<ForceLine> forceLines(const FunicularResult& f, double spacing = 0);

// ---- the drawing
struct StructureDiagramRequest {
    std::vector<std::shared_ptr<const ON_Geometry>> forms;
    const Result* read = nullptr;              // 52A's reading (supports, regions); else the layout's or the funicular's
    const FunicularResult* funicular = nullptr;  // 52B: the force flow and the deviation (none: those left out)
    const LayoutResult* layout = nullptr;      // 52C: the members (none: only form, supports, force flow)
    const Quick* quick = nullptr;              // 52D: the card beside the steps
    std::vector<const LayoutResult*> layouts;  // compare: each system's layout (an axonometric each, side by side)
    std::vector<const Quick*> quicks;          // compare: their quick numbers (a card under each)
    std::string kind = "steps";                // steps, axon, section, plan, views, compare
    const DiagramStyle* style = nullptr;       // null: the default (Lineage)
    double metersPerUnit = 1;
    bool zh = false;
    bool flow = true;                          // axon / section / plan: the force flow too
    bool card = true;                          // steps: 52D's card beside them
    ON_3dVector from = ON_3dVector::UnsetVector;  // the axonometric's eye (unset: the style's)
};

struct StructureDiagramInfo {
    int primary = 0, secondary = 0, supports = 0, flowLines = 0, tensionLines = 0, marks = 0, tinted = 0, behind = 0;
    std::vector<std::string> notes;
};
DiagramSheet structureDiagram(const StructureDiagramRequest& rq, StructureDiagramInfo* info = nullptr);

// Kinds the drawing knows ("steps", "axon", "section", "plan", "views", "compare").
const std::vector<std::string>& structureDiagramKinds();

// Whether a system's members stand inside its form (a frame, a core, trusses under a roof): then the form is drawn
// see-through over them.
bool membersInside(Grid g);

// The checks a program can make of a structure drawing: no black dashes anywhere (that is the step before); red only on a
// step's own members; members, supports and (when a funicular was given) force lines drawn; marks not repeating a value.
std::vector<std::string> checkStructureDiagram(const DiagramSheet& sheet);

}  // namespace dn::structure

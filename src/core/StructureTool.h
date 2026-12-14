// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52E (docs/commands/batch52_structure.md, "52E" item 2): what MCP's `structure` tool does, on the document. Concept
// only, to be confirmed by a structural engineer. The window (MainWindowStructure.cpp) turns the request into this and
// writes the picture files; the bridge (McpStructSystem.cpp) is the tool's schema and its text.
//
//   op=systems    the 16 systems: id, names, family, what it is, why, and its representative works (name, author, year,
//                 one line why); system= for one
//   op=suggest    52A's reading of the forms (curvature shares, supports, span, rise, cantilever, openings) and the
//                 candidates (score, reasons, risks, rule-of-thumb sizes, two works each), ranked with 52B's deviation
//                 when deviation=true (the default); nothing drawn
//   op=funicular  52B: the deviation from the compression-only form (largest and where, 90th percentile, reading, zones,
//                 marks each value once) and the candidates re-ranked; nothing drawn
//   op=layout     52C for a system (default 52A's first): drawn on the document (one undo step) with 52D's quick numbers
//   op=compare    52A's candidates (or systems=[...]) laid out in memory and compared: member length, nodes, panels, not
//                 flat, shell, deviation, what to leave, checks out of range, with each one's reasons and risks and a line
//                 on why the first ranks above the next; draw=true lays them out side by side on the document instead
//   op=diagram    the structure drawn in the diagram grammar (core/StructureDiagram.h): kind=steps|axon|section|plan|views
//                 for system= (default 52A's first), worked out in memory; the window writes path= or answers the picture;
//                 kind=compare (or op=compare with a picture asked for) draws the compared systems side by side, each
//                 one's quick-number card under it
//
// Lengths in the answers are metres (and millimetres for sizes) whatever the model's units.

#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/StructureSuggest.h"
#include "core/nodes/Json.h"

namespace dn::structure {

struct ToolRequest {
    std::string op = "suggest";
    std::vector<ObjectId> ids;          // the forms
    std::string system;                 // layout, diagram (empty: 52A's first candidate); systems: one
    std::vector<std::string> systems;   // compare: these (empty: 52A's candidates)
    std::optional<double> ground;       // model units
    std::vector<ON_3dPoint> supports;   // model units
    std::string use;                    // roof, floors
    std::string material;               // steel, timber, concrete
    std::string grid;                   // layout: a grid source
    double spacing = 0;                 // model units
    int storeys = 0;
    std::string direction = "auto";
    int count = 3;                      // candidates (0: all)
    bool deviation = true;              // suggest, compare: rank with 52B's deviation
    int density = 0;                    // funicular points (0: the default)
    std::string mode = "auto";          // funicular: auto, compression, tension
    bool draw = false;                  // compare: lay them out on the document
    bool shell = true, solids = true, live = true;
    std::string kind = "steps";         // diagram
    bool zh = false;
    bool flow = true, card = true;      // diagram
    bool picture = false;               // compare: also draw the comparison sheet (the window writes or answers it)
};

struct ToolAnswer {
    bool ok = false;
    std::string error;
    std::string text;      // what the tool answers (English, the numbers in metres)
    json::Value data;      // the same as JSON
    bool changed = false;  // the document changed (layout, compare draw=true)
    std::optional<DiagramSheet> sheet;  // diagram
    bool needSupports = false;
};

ToolAnswer structureTool(Document& doc, const ToolRequest& rq);

// A system as JSON (id, names, family, summary, why; with its references when asked).
json::Value systemJson(const System& s, bool references = true);
// The ops (in order).
const std::vector<std::string>& structureToolOps();

}  // namespace dn::structure

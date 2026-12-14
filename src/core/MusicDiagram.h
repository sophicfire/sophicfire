// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 64D (docs/commands/batch64_music_space.md, "64D 给 AI 和分步图"): a score as a four-step sheet in the user's
// architecture diagram grammar (core/Diagram.h, the "lineage" style): SCORE (the notes laid flat, time along x, pitch
// along y) -> RHYTHM (a post a big beat, the strong beats tallest) -> GRID (bays by the metre, the downbeat's wider, as
// Bars to Bays lays them out) -> MASS (a block a bay, as tall as the mean pitch sounding in it). Each tile shows the step before as
// context and its own objects as this step's (red). The steps are plain DiagramSteps, so the same sheet is drawn by MCP's
// diagram source=music, exported as SVG / PDF / PNG, checked by checkDiagram, and written to the storyboard (card 39X2)
// as four frames by diagram op=sequence source=music. Model geometry in metres; nothing is added to a document.
// No Qt here.

#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Music.h"

namespace dn::music {

struct SpaceSheetSpec {
    double beat = 2;          // metres a beat (a quarter note) along x
    double semitone = 0.5;    // metres a semitone along y (the score tile)
    double depth = 7;         // metres deep (the grid and the masses)
    double minHeight = 3, maxHeight = 10;  // the masses: the lowest bay's mean pitch to the highest's
    double downbeat = 1.5, secondary = 1.25;  // the bays: a downbeat's width, a secondary accent's, times a plain bay
    int maxNotes = 400;       // drawn in the score tile at most (the rest left out, said in notes)
};

struct SpaceSheet {
    std::vector<DiagramStep> steps;     // four: score, rhythm, grid, mass
    std::vector<std::string> methods;   // per step: the nodes that make it in a graph (for the storyboard's frames)
    std::vector<std::string> notes;     // what was simplified
    int bays = 0;                       // how many bays the grid has
};

// The sheet for a score. False with `why` when it has no notes or no bars.
bool spaceSheet(const Score& s, SpaceSheet& out, std::string& why, const SpaceSheetSpec& spec = {});
// Ready to draw: axonometric, metres, the four tiles in one row.
DiagramRequest spaceSheetRequest(const SpaceSheet& sheet, const DiagramStyle* style = nullptr);

// The score a document keeps by name, or its only one when `name` is empty. False with `why` (no score, several and no
// name, no such name: the names it has).
bool keptScore(const Document& doc, const std::string& name, Score& out, std::string& why);

}  // namespace dn::music

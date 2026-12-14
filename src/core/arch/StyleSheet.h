// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49F (docs/commands/arch_styles.md §12): the style comparison sheet. The same masses made into buildings in
// several styles (as ArchStyle and Building Rules make them), one diagram tile a style, drawn in the diagram grammar
// (core/Diagram.h) side by side for the user to choose. The buildings are not added to the model.

#include <memory>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/arch/ArchFit.h"

class ON_Geometry;

namespace dn {
class Document;
}

namespace dn::arch::style {

struct SheetResult {
    std::vector<DiagramStep> steps;  // one a style, in the order given
    std::vector<std::string> styles; // their ids
    std::vector<std::string> notes;  // a style not read, warnings
    long long faces = 0;
    // Card 65A: each step's building (its parts as Building Rules made them, and the masses) for check style_fit.
    std::vector<fit::Building> buildings;
};
// `styles`: names, ids or mixes ("modernist+chinese-courtyard:0.3" mixes; a phrase in quotes is read as said). At most
// 8. `detail`: simple (default: no mullions, the components' simple reading) or full. `model` gives the units (may be
// null: millimetres).
// Card 65C: `typology` keep (default: the masses as they are) or regroup (each style with a typology layer lays the
// masses' footprints out by its type first, the masses drawn as dashed "previous" outlines; ArchTypology.h).
bool styleSheet(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const std::vector<std::string>& styles, const Document* model,
                SheetResult& out, std::string& why, const std::string& detail = "simple", const std::string& typology = "keep");

// The diagram style the sheet is drawn in: the default (the user's grammar) with no hidden edges.
const DiagramStyle& sheetDiagramStyle();

// The default set when none is given: four that read apart (classical, modernist, chinese-courtyard, and one more by
// the masses: a tall mass brutalism, a low one huizhou).
std::vector<std::string> defaultSheetStyles(double heightMetres);

}  // namespace dn::arch::style

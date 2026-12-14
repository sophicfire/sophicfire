// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61D (docs/commands/batch61_form_styles.md "61D" item 4): the form language comparison sheet. The same shape
// (the selected solid, or one of card 61A's test shapes: a long box, a flat cylinder, a blob, a thick curve) made in
// several languages, one diagram tile a language side by side (core/Diagram.h's grammar: white masses, black lines, a
// light tint of the language's colour), each with what style_fit says and its gaps, for the user (the "Form language"
// window, FormStyle Sheet=) or an AI (compare_styles kind=form) to choose from. Nothing is added to the model.
// Plain C++, no Qt.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/FormBase.h"
#include "core/FormMoves.h"
#include "core/StyleFit.h"

class ON_Geometry;

namespace dn::form {

// Card 61A's test shapes, in millimetres: "box" (120 x 40 x 24), "cylinder" (R32 x 12), "blob" (an ellipsoid 80 x 56 x
// 44), "tube" (an R9 pipe along an S curve). `scale` multiplies them (a model in metres: 0.001). Null for another name.
std::shared_ptr<const ON_Geometry> testShape(const std::string& which, double scale = 1);
const std::vector<std::string>& testShapeNames();  // box, cylinder, blob, tube
// Card FORMUSE: testShape also makes "shell" and "vessel", two real bases made the base-surface way with SectionCage
// (SubD; core/FormBase.h testBaseLine), and their named loops (scale 1).
const std::vector<std::string>& testBaseNames();  // shell, vessel
std::vector<BaseLoop> testShapeLoops(const std::string& which);
std::string testShapeSpec(const std::string& which);  // its SectionCage spec (RunOptions::cageSpec)

// One language run on the shape (a dry run: nothing in a document).
struct LanguageRun {
    std::string token;   // as given: an id, a name, a "base+other:0.3" mix, or JSON text
    std::string id, name, nameZh, colour;
    bool ok = false;     // ran (some steps may still be gaps)
    std::string why;     // not run: the language did not read, or nothing could run
    std::shared_ptr<const ON_Geometry> result;
    int done = 0, steps = 0;
    FitResult fit;
    std::vector<std::string> gaps;   // "step 3 groove: Groove could not close the solid"
    std::string report;              // run.report(false)
    double seconds = 0;
    bool cancelled = false;          // card 61E: stopped by its cancel flag (not ok; nothing to show or apply)
    std::shared_ptr<const MovesRun> moves;  // card 61E: the whole run (each step's shape), for applyToDocument
    // Card FORMUSE: on a real base (MovesRun::onBase): the result's likeness to the base (each view's silhouette), its
    // named loops still on the surface, and what to say (the run's notes, a likeness drop over kLikenessDropAllowed).
    bool onBase = false;
    BaseLikeness likeness;
    int loopsKept = 0, loopsTotal = 0;
    std::vector<std::string> baseNotes;
};
// The language a token names: an id or name, JSON text, or "base+other:0.3+third:0.2" (the base mixed with the others).
bool languageOfToken(const std::string& token, Json& out, std::string& why);
// `tol` the model's absolute tolerance for the shape's size; `stepSeconds` / `totalSeconds` the run's limits (a preview
// keeps them short).
// Card 61E: `cancel` and `progress` as RunOptions' (a run off the UI thread, with a Cancel button).
LanguageRun runLanguage(const ON_Geometry& shape, const std::string& token, double tol, double stepSeconds = 12, double totalSeconds = 30,
                        const std::atomic<bool>* cancel = nullptr, std::function<void(int step, int steps, const std::string& op)> progress = {},
                        const std::vector<BaseLoop>* loops = nullptr, int base = -1, const std::string& cageSpec = {}, bool mergeBase = true);
// Card FORMUSE: the base lines of a run (notes, likeness to the base, loops kept) as text; empty when not on a base.
std::string baseText(const LanguageRun& run);

// A tile for a run: its title (the names, cut to fit), caption (style_fit and gaps, short), the result tinted.
DiagramStep tileOf(const LanguageRun& run);

struct FormSheetResult {
    std::vector<LanguageRun> runs;   // one a token, in order (the ones that did not run too, with why)
    std::vector<DiagramStep> steps;  // one a run that made something
    std::vector<std::string> notes;
};
// At most 8 languages.
bool formSheet(const ON_Geometry& shape, const std::vector<std::string>& tokens, double tol, FormSheetResult& out, std::string& why,
               double stepSeconds = 10, double totalSeconds = 20, double sheetSeconds = 70);
// The sheet's diagram style: the default grammar with no hidden edges (a fillet's many tangent edges would fill the
// tile with dashes) and four tiles a row.
const DiagramStyle& formSheetStyle();
// The default languages when none are named: four that read apart (one of each family and a designer).
std::vector<std::string> defaultSheetLanguages();

// Every text of the sheet as boxes in sheet units, and whether any two overlap (titles, captions, numbers): the card's
// "labels must not overlap". The problems as sentences; empty when none.
std::vector<std::string> labelOverlaps(const DiagramSheet& sheet);

}  // namespace dn::form

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61E (docs/commands/batch61_form_styles.md "61E"): the ready-made preview pictures of the form languages. Each
// library language made once on the standard test shape (the long box) and drawn as one tile of the comparison sheet
// (FormSheet.h's tileOf, formSheetStyle), kept as data/form_styles/previews/<id>.png beside <id>.json: what the run gave
// (style_fit, steps, gaps) and the hash of the language's resolved JSON it was made from. The Form language window shows
// these instead of making every ticked language (tools/form_styles/make_previews.py makes them again; a test fails when
// a language's JSON no longer matches its picture's hash). Plain C++, no Qt.

#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/FormSheet.h"

namespace dn::form::previews {

// The languages that get a preview: every library language but neutral (the base the others lay themselves over).
std::vector<std::string> previewIds();
// The hash of a language's JSON with its parents laid under it (FNV-1a 64, 16 hex digits); empty, with why, when the id
// does not resolve.
std::string languageHash(const std::string& id, std::string* why = nullptr);

// What a preview says beside its picture.
struct Meta {
    std::string id, hash, name, nameZh;
    int passed = 0, total = 0, done = 0, steps = 0;
    std::vector<std::string> gaps;    // "step 3 groove: ..."
    std::vector<std::string> misses;  // style_fit's failing rows: "fillet_tiers: 1, needs at least 2"
    std::string fit;                  // style_fit's text
    double seconds = 0;               // how long the run took when the preview was made
    bool made = false;
    std::string why;                  // not made
    // Card 61F: every style_fit measure on the result (StyleFit.h measureAll), name and value: the distinctness check
    // (form61f_languages_distinct, tools/form_styles/distinctness.py) compares the languages by these.
    std::vector<std::pair<std::string, double>> measures;
};
Meta metaOf(const LanguageRun& run, const std::string& hash);
std::string metaJson(const Meta& m);
bool readMeta(const std::string& text, Meta& out, std::string& why);

// The request drawing a run as its preview: one tile in the form sheet's style (millimetres).
DiagramRequest previewRequest(const LanguageRun& run);

// Pixels per sheet unit of the pictures (a tile 310 x 300 units: 620 x 600 pixels).
constexpr double kPreviewScale = 2.0;
// Card FORMUSE: the preview set (the same languages on other bases, <id>@<shape>.png) is drawn smaller: 310 x 300.
constexpr double kSetScale = 1.0;
// The bases of the preview set after the long box (<id>.png): a tube, a blob and a SectionCage base (core/FormBase.h).
inline const char* const kSetShapes[] = {"tube", "blob", "shell"};
// The time a run of a language gets, for the pictures and for the window's runs alike: FormStyle's own (RunOptions'
// defaults), so a picture shows what Build makes (a shorter limit left slow steps out of the pictures).
constexpr double kStepSeconds = 25, kRunSeconds = 70;

}  // namespace dn::form::previews

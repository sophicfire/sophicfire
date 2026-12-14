// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61D (docs/commands/batch61_form_styles.md "61D"): how people say a form language, read into languages and a mix
// table (weights), in English and Chinese:
//   "做成硬表面，像工业产品那样克制"        -> restrained-industrial (family hard surface)
//   "有机硬表面，七分流线三分机械"          -> streamline 0.7, biomechanical 0.3 (机械 read in the organic family)
//   "参考塞拉的手法做一个入口雕塑"          -> steel-band (Serra), use: an entrance sculpture
//   "70% streamline 30% military", "like Colani but with seams", "after Hepworth"
// Rules, not a language model: the languages' ids, names, aliases and the people they refer to found in the words, the
// longest first (English as whole words); a few plain words (机械, industrial, sculpture ...) that point to a language
// by the family said beside them; weights next to a name (70%, 0.3, 七分, 三成, 百分之三十, half); a family word alone
// (硬表面, organic hard surface) gives that family's plainest language; what it is for (入口雕塑, a pavilion, hand-held)
// gives the scale and how it stands. A name after "参考", "像", "after", "like", "in the style of" that nothing
// matches is said back as not in the library (write one: write_style kind=form). A word with several readings and no
// family to choose by is not guessed: `ask` with candidates. Our own words and rules. No Qt.

#include <string>
#include <vector>

#include "core/FormStyle.h"

namespace dn::form::say {

using Json = dn::json::Value;

struct Reading {
    struct Part {
        std::string id;      // a form language (library, the document's or the user's)
        double weight = 0;   // the shares add up to 1
        std::string said;    // the words it was read from
        std::string how;     // "name", "person", "word" (a plain word read by family), "family" (the family's plainest)
    };
    std::vector<Part> parts;           // heaviest first
    std::string family;                // hard-surface, organic-hard-surface, sculpture (empty: not said)
    std::string use;                   // what it is for: "entrance sculpture", "pavilion", "hand-held", "furniture", "public sculpture"
    std::string scale;                 // grounding.scale for the use (hand, furniture, body, walk-in, landscape)
    std::string ground;                // grounding.ground for the use (standing, base ...)
    double sizeMetres[3] = {0, 0, 0};  // a typical size for the use, longest first (0: none)
    bool pavilion = false;             // the words ask for something to walk into (展亭, pavilion)
    std::vector<std::string> unknown;  // names said that no language is: a designer, sculptor or movement to write
    std::string ask;                   // a question when a word could be read several ways (empty: none)
    std::vector<std::string> candidates;
    std::vector<std::string> notes;
    bool empty() const { return parts.empty() && unknown.empty() && family.empty() && use.empty(); }
    std::string base() const { return parts.empty() ? std::string() : parts.front().id; }
    // For Mix= (FormStyle Mix=, intent op=form_style mix=): "biomechanical 0.3" ("biomechanical:0.3" for a command line).
    std::string mixText(bool commandLine = false) const;
};

Reading read(const std::string& text);

// The language the reading says: the base mixed with the rest (the lighter ones' own operations added after the base's,
// see Library::mix), the use's grounding laid on; named `id` (default "as-said-<base>") with the phrase as its summary.
// False with why (nothing read, a name unknown, a question open).
bool languageOf(const Reading& r, Json& out, std::string& why, const std::string& id = {}, const std::string& phrase = {});

// For find_styles kind=form: the reading as a table (language, share, read from), the use, the unknown names, the
// question; then how to use it (FormStyle, intent op=form_style, write_style kind=form phrase=). Empty when nothing read.
std::string readingText(const Reading& r, const std::string& phrase);

// Card 61D: which group a language sits in for the window and the lists: "hard-surface", "organic-hard-surface",
// "sculpture", "designer" (a designer's own language), "sculptor" (a sculptor's own), "own" (the document's or the
// user's). A person's own language: its name begins with (or is the end of) one of the people it refers to.
std::string groupOf(const std::string& id);

}  // namespace dn::form::say

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49F (docs/commands/arch_styles.md §12): how people say a style, read into styles, weights, a work and changes.
//   "in the style of Le Corbusier", "after Mies's Barcelona Pavilion", "like Wright but with a flat roof",
//   "70% modern 30% Chinese", "Mies's facade with a Huizhou roof", "late Corbusier",
//   "参考柯布西耶的风格", "参考密斯的巴塞罗那馆", "像赖特那样，但用坡屋顶", "七分现代三分中式", "密斯的立面，加上徽派的屋顶".
// Rules, not a language model: names (ids, names in both languages, aliases) and works found in the words, the longest
// first; weights next to them (70%, 0.3, 七分, 三成, 百分之三十); a layer word next to a name takes only that layer
// ("Huizhou roof", "徽派的屋顶"); feature words anywhere else are changes ("pitched roof", "no balconies", "红砖"); a name
// after "in the style of", "after", "like", "参考", "像" that nothing matches is said back as not in the library.

#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"

namespace dn::arch::style {

struct Reading {
    struct Part {
        std::string id;      // a style (library, the document's or the user's)
        double weight = 0;   // whole parts: their share (adding up to 1); layer parts: 0
        std::string layer;   // empty: the whole style; else only this layer is taken from it
        std::string said;    // the words it was read from
    };
    std::vector<Part> parts;
    std::string base;        // the style the rest is laid on (the heaviest whole part)
    std::string work;        // a representative work named (about.works[].name)
    std::string workStyle;   // the most specific style listing it
    struct Change {
        std::string layer, field;  // "roof", "type"; field "ops" with op set: a massing operation added / taken away
        Json value;
        std::string op;            // "set", "add", "remove" (massing ops)
        std::string said;          // "pitched roof"
    };
    std::vector<Change> changes;
    std::vector<std::string> unknown;  // names said that no style is: an architect, work or movement to write
    std::vector<std::string> notes;
    bool empty() const { return parts.empty() && work.empty() && changes.empty() && unknown.empty(); }
    // For Mix= (ArchStyle Mix=, Architectural Style's Mix): "chinese-courtyard 0.3; roof=huizhou" (empty: none).
    std::string mixText(bool commandLine = false) const;
};

Reading readPhrase(const std::string& text);

// The style the reading says: the base mixed with the rest, the work's features laid on, the changes over it; named
// `id` (default "as-said-<base>") with the phrase as its summary. False with why (nothing read, or a name unknown).
bool styleOf(const Reading& r, Json& out, std::string& why, const std::string& id = {}, const std::string& phrase = {});

// For find_styles: the reading as a table, then how to use it (ArchStyle, Architectural Style, write_style).
std::string readingText(const Reading& r, const std::string& phrase);

}  // namespace dn::arch::style

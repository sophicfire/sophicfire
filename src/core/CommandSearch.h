// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// find_commands by words (batch 28A, docs/commands/mcp_ai_followups.md): each word of the query scores where it is
// found in a command (its name, its label, its guide's one line, its menu, its id); the commands are listed by score,
// and one no word reaches is not listed. "array along a direction" finds ArrayCrv ("along a path curve") and
// ArrayLinear ("in any direction") before the other arrays. Small words (a, the, of ...) count only when the query
// has nothing else.

#include <cstddef>
#include <string>
#include <vector>

namespace dn {

struct CommandSearchEntry {
    std::string name;   // what is typed: "ArrayCrv" (its words: "array", "crv")
    std::string id;     // "transform.array_crv"
    std::string label;  // the menu's or button's words: "Along Curve"
    std::string menu;   // the menu path's words
    std::string what;   // the guide's one line, when it has one
    bool guide = false;
    bool done = false;  // a finished command (before partial ones with the same score)
    // Batch 30A (docs/commands/ai_native_schema.md): its exported structure's words (prompts, what they want, options and
    // their values). A word found only here counts a little, and lists a command none of the other fields reach.
    std::string structure;
    // Card 53E: its Chinese name on the first line, then its label's ("柱\n柱"). A Chinese word of the query (a run of
    // characters past ASCII, no spaces needed) is looked for inside it: the whole name or label counts most.
    std::string zh;
};

// The query's words, lower case, singular ("curves" -> "curve"), small words dropped unless nothing else is left.
std::vector<std::string> searchWords(const std::string& query);

// How well the entry fits the words (0: no word found in it).
int commandSearchScore(const CommandSearchEntry& e, const std::vector<std::string>& words);

// The entries the query finds, best first (equal scores: done ones, then those with a guide, then in their order).
// An empty query finds every entry, in its order.
std::vector<std::size_t> searchCommands(const std::vector<CommandSearchEntry>& entries, const std::string& query);

}  // namespace dn

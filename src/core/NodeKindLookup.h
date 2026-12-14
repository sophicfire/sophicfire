// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44F (docs/commands/batch44_plan.md, 第 43 批留下的): a quick lookup of the node kinds AI clients use most, by task,
// and the concept words that name one kind exactly ("construct plane" is the kind `plane`, "cross product" `vec.cross`).
// nodes_kinds puts a kind named by such words first; `nodes_kinds common=true` and `get_guide nodes/kinds` give the table.

#include <string>
#include <vector>

namespace dn {

struct KindLookupRow {
    const char* task;                 // "Points and vectors"
    std::vector<const char*> kinds;   // keys, most used first
};
// The table, task by task (each key a kind that exists: tests/test_node_params_44f.cpp checks).
const std::vector<KindLookupRow>& kindLookupTable();
// The kind a phrase names exactly ("construct plane", "xy plane" -> "plane"), compared in lower case with spaces, '-' and
// '_' alike; empty when none.
std::string kindForConcept(const std::string& phrase);
// Every concept phrase, with its kind (for the table's text and the tests).
const std::vector<std::pair<const char*, const char*>>& kindConcepts();
// The table as text (markdown): one line per task, "key (Name)" each, then the concept words.
std::string kindLookupText();

}  // namespace dn

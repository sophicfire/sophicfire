// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 34B (docs/commands/ai_freeform.md): the numbers behind intent's free-form building ops (src/McpIntentFreeform.cpp),
// kept here without Qt so the core tests run them: which ops plain words ask for, the floor levels of a mass, and the
// control point counts tried when rebuilding to a deviation.

#include <string>
#include <vector>

namespace dn::intent {

// The free-form ops plain words ask for, best first ("loft a shell": envelope; "cut floors": floors; "panelize": panelize).
std::vector<std::string> freeformOpsForQuery(const std::string& query);

// The levels of floor slabs (their tops) in a mass from `bottom` to `top`: `first` (default bottom + height), then every
// `height`, up to `last` (default: the last one more than `clearance` below the top), at most `count` (0: no limit).
std::vector<double> floorLevels(double bottom, double top, double height, double first, double last, int count, double clearance);

// Rebuilding to a deviation: the next point count to try, given the counts that were within it (ok) and over it (not);
// 0 when the search is done (the answer is the smallest count known to be within it). Doubles from `start` until one is
// within, then halves the gap; never above `most`.
int nextPointCount(int start, int most, const std::vector<int>& within, const std::vector<int>& over);

}  // namespace dn::intent

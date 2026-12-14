// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Commands that only work with OCCT (docs/commands/direct_modeling.md, 第 4 节第 5 条): without it their buttons are
// greyed and running them says why. Batch 25: OffsetFace, DraftFace, Thicken, RemoveFeature.

#include <string>
#include <string_view>

namespace dn {

// Whether the command (by name, any case) is one that needs OCCT.
bool needsOcct(std::string_view command);
// Empty when the command can run; otherwise a sentence saying it needs OCCT, which this build does not have.
std::string occtMissing(std::string_view command);

}  // namespace dn

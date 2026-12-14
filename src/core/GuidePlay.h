// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Giving a waiting command a click or a part without a window, as MCP's send_input does: used by the guides' test
// (tests/test_command_guides.cpp) and by the command structure's walk (core/CommandSchema.h, batch 30A).

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class CommandRunner;

// A click at `p`: an edge, face or curve when the prompt asks for one (the nearest to the point, as the window picks what
// is under the cursor; a face also for a prompt that places on the face under the cursor, as RoundHole's), otherwise the
// point itself.
Input guideClickAt(const Document& doc, const Prompt& prompt, const ON_3dPoint& p);

// select_parts (`many`) or send_input part= on object `id`, as the window does them: `kind` is "faces" / "edges" /
// "vertices" (or "face" ...), `indices` the parts. "" when given, else why not.
std::string guideGivePart(Document& doc, CommandRunner& run, ObjectId id, bool many, std::string kind, const std::vector<int>& indices);

}  // namespace dn

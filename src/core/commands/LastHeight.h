// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 27B (docs/commands/mcp_ai_modeling.md): Enter on a solid's height prompt (Box, Cylinder, Cone, TruncatedCone,
// Tube, Pyramid) takes the last height given to that command while the program runs; before the first, the base's width
// or diameter. Escape still cancels.

#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <string>

namespace dn {

// The last height (its size, without sign) given to this command.
inline std::optional<double>& lastHeight(const std::string& command)
{
    static std::map<std::string, std::optional<double>> heights;
    return heights[command];
}

inline void rememberHeight(const std::string& command, double h)
{
    if (std::isfinite(h) && std::abs(h) > 0) lastHeight(command) = std::abs(h);
}

// The height Enter takes: the last one, else `first` (the width, the diameter).
inline double enterHeight(const std::string& command, double first) { return lastHeight(command).value_or(first); }

// The prompt's words for Enter: "Height. Press Enter for 5" or "Height. Press Enter to use the width".
inline std::string heightPromptText(const std::string& command, const char* what, const char* firstNoun)
{
    if (const auto h = lastHeight(command)) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.6g", *h);
        return std::string(what) + ". Press Enter for " + buf;
    }
    return std::string(what) + ". Press Enter to use the " + firstNoun;
}

}  // namespace dn

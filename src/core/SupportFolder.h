// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Per-user data, for the parts without Qt: ~/Library/Application Support, %APPDATA% on Windows,
// $XDG_DATA_HOME or ~/.local/share on Linux (AppPlaces.h, src/scripting/dnurbs.py and tools/dnurbs_ctl.py the same); empty when not known.
#include <cstdlib>
#include <string>

namespace dn {

inline std::string supportFolder()
{
#ifdef _WIN32
    const char* h = std::getenv("APPDATA");
    return h ? h : "";
#else
#ifdef __linux__
    if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x == '/') return x;
    const char* const under = "/.local/share";
#else
    const char* const under = "/Library/Application Support";
#endif
    const char* h = std::getenv("HOME");
    return h && *h ? std::string(h) + under : std::string();
#endif
}

}  // namespace dn

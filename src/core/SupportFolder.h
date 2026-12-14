// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Per-user data, for the parts without Qt: ~/Library/Application Support, %APPDATA% on Windows; empty when not known.
#include <cstdlib>
#include <string>

namespace dn {

inline std::string supportFolder()
{
#ifdef _WIN32
    const char* h = std::getenv("APPDATA");
    return h ? h : "";
#else
    const char* h = std::getenv("HOME");
    return h && *h ? std::string(h) + "/Library/Application Support" : std::string();
#endif
}

}  // namespace dn

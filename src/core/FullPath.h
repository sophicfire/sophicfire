// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A file's full path as it is typed: /folder/file on the Mac and Linux, C:\folder\file, C:/folder/file or
// \\machine\share on Windows.
#include <string_view>

namespace dn {

inline bool isFullPath(std::string_view p)
{
#if defined(_WIN32)
    const auto slash = [](char c) { return c == '/' || c == '\\'; };
    const bool drive = p.size() > 2 && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' && slash(p[2]);
    return drive || (!p.empty() && slash(p[0]));
#else
    return !p.empty() && p[0] == '/';
#endif
}

// Where the file's own name begins in a path (0 when it is the name alone).
inline size_t fileNameStart(std::string_view p)
{
#if defined(_WIN32)
    const size_t at = p.find_last_of("/\\:");
#else
    const size_t at = p.rfind('/');
#endif
    return at == std::string_view::npos ? 0 : at + 1;
}

}  // namespace dn

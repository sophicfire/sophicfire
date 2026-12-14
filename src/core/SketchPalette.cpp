// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SketchPaint's colours (docs/commands/sketch_groups_paint.md).
#include "core/SketchPalette.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace dn {

namespace {
std::vector<PaletteColor>& palette()
{
    static std::vector<PaletteColor> p{
        {"Default", ON_Color::UnsetColor},
        {"WarmWhite", ON_Color(0xf0, 0xed, 0xe6)},
        {"Brick", ON_Color(0xc8, 0x55, 0x3a)},
        {"Ochre", ON_Color(0xd4, 0x92, 0x2f)},
        {"GreyBlue", ON_Color(0x4a, 0x7c, 0x8a)},
        {"GreyGreen", ON_Color(0x6b, 0x8f, 0x7a)},
        {"DarkGrey", ON_Color(0x3a, 0x3a, 0x3a)},
        {"Sand", ON_Color(0xe3, 0xcf, 0xa4)},
        {"Sky", ON_Color(0x9f, 0xc3, 0xd9)},
        {"Leaf", ON_Color(0x8f, 0xb3, 0x6a)},
        {"Stone", ON_Color(0xa7, 0xa3, 0x9a)},
        {"White", ON_Color(0xff, 0xff, 0xff)},
    };
    return p;
}
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string hexName(const ON_Color& c)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", c.Red(), c.Green(), c.Blue());
    return buf;
}
}  // namespace

const std::vector<PaletteColor>& sketchPalette() { return palette(); }

int paletteIndex(const ON_Color& c)
{
    auto& p = palette();
    for (size_t i = 0; i < p.size(); ++i)
        if (p[i].color == c) return int(i);
    p.push_back({hexName(c), c});
    return int(p.size()) - 1;
}

int paletteIndexNamed(const std::string& text)
{
    std::string t = text;
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    if (t.empty()) return -1;
    if (t[0] == '#' && t.size() == 7) {
        unsigned r = 0, g = 0, b = 0;
        if (std::sscanf(t.c_str() + 1, "%02x%02x%02x", &r, &g, &b) == 3) return paletteIndex(ON_Color(int(r), int(g), int(b)));
        return -1;
    }
    const auto& p = palette();
    const std::string l = lower(t);
    for (size_t i = 0; i < p.size(); ++i)
        if (lower(p[i].name) == l) return int(i);
    for (size_t i = 0; i < p.size(); ++i)
        if (lower(p[i].name).rfind(l, 0) == 0) return int(i);
    return -1;
}

}  // namespace dn

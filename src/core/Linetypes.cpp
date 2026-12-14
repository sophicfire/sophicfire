// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Linetypes.h"

#include <algorithm>
#include <cmath>

namespace dn {

const std::vector<ON_Linetype>& standardLinetypes()
{
    static const std::vector<ON_Linetype> list = [] {
        std::vector<ON_Linetype> v;
        int i = 0;
        for (const ON_Linetype* l : {&ON_Linetype::Continuous, &ON_Linetype::Dashed, &ON_Linetype::Hidden, &ON_Linetype::Center,
                                     &ON_Linetype::DashDot, &ON_Linetype::Dots, &ON_Linetype::Border}) {
            ON_Linetype c(*l);
            c.SetIndex(i++);
            v.push_back(c);
        }
        return v;
    }();
    return list;
}

bool isSolid(const ScreenPattern& p) { return std::all_of(p.begin(), p.end(), [](float v) { return v == 0; }); }

ScreenPattern screenPattern(const ON_Linetype& lt)
{
    // The standard ones by name, in DNURBS's own pixel lengths (docs/commands/linetypes.md, item 1).
    const ON_wString name = lt.Name();
    auto is = [&](const wchar_t* n) { return ON_wString::EqualOrdinal(name, ON_wString(n), true); };
    if (is(L"Continuous")) return {0, 0, 0, 0, 0, 0};
    if (is(L"Dashed")) return {8, 4, 0, 0, 0, 0};
    if (is(L"Hidden")) return {4, 3, 0, 0, 0, 0};
    if (is(L"Center")) return {16, 4, 4, 4, 0, 0};
    // Dots 2.5 pixels long (with a 1.5 pixel line, about square): 1 pixel was too small to see.
    if (is(L"DashDot")) return {10, 4, 2.5f, 4, 0, 0};
    if (is(L"Dots")) return {2.5f, 3.5f, 0, 0, 0, 0};
    if (is(L"Border")) return {12, 4, 12, 4, 2.5f, 4};
    // Others (a file's own): their segments, scaled so the whole pattern is about 24 pixels; at most three dash-gap
    // pairs (longer patterns are cut there).
    const int n = lt.SegmentCount();
    if (n < 2) return {0, 0, 0, 0, 0, 0};
    double total = 0;
    for (int i = 0; i < n; ++i) total += std::abs(lt.Segment(i).m_length);
    if (!(total > 0)) return {0, 0, 0, 0, 0, 0};
    const double k = 24.0 / total;
    ScreenPattern p{0, 0, 0, 0, 0, 0};
    int slot = 0;
    for (int i = 0; i < n && slot < 6; ++i) {
        const ON_LinetypeSegment s = lt.Segment(i);
        const bool line = s.m_seg_type == ON_LinetypeSegment::eSegType::stLine;
        // Dash and gap slots alternate: two lines or two spaces in a row add up in one slot.
        if ((slot % 2 == 0) != line) {
            if (slot > 0) p[size_t(slot - 1)] += float(std::abs(s.m_length) * k);
            continue;
        }
        p[size_t(slot)] = std::max(line ? 2.5f : 0.0f, float(std::abs(s.m_length) * k));
        ++slot;
    }
    if (slot % 2) p[size_t(slot)] = 2;  // a pattern ending on a dash: a gap after it
    return p;
}

}  // namespace dn

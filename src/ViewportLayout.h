// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Which of the four viewports show (docs/commands/view_navigation.md, docs/commands/iso_views_capture.md). A maximized
// viewport (MaxViewport, a double click on its title) shows alone until toggled back, the others only hidden. A closed
// one (OneView, CloseViewport) stays away until 4View opens all four again.

#include <array>
#include <cstddef>

struct ViewportLayout {
    std::array<bool, 4> closed{};
    int maximized = -1;  // index, or -1

    // Past the four (a page layout's views, docs/commands/layouts_details.md): shown where they are.
    bool visible(int i) const
    {
        if (i < 0 || i >= int(closed.size())) return true;
        return maximized >= 0 ? i == maximized : !closed[size_t(i)];
    }
    int openCount() const
    {
        int n = 0;
        for (bool c : closed) n += !c;
        return n;
    }
    // MaxViewport: `i` alone, or (when it is maximized already) back to the open ones.
    void toggleMaximize(int i) { maximized = maximized == i ? -1 : i; }
    // OneView: every viewport but `i` closed; `i` fills the area.
    void oneView(int i)
    {
        for (size_t k = 0; k < closed.size(); ++k) closed[k] = int(k) != i;
        maximized = -1;
    }
    // CloseViewport: false when `i` is the only one open (or closed already).
    bool close(int i)
    {
        if (closed[size_t(i)] || openCount() <= 1) return false;
        closed[size_t(i)] = true;
        if (maximized == i) maximized = -1;
        return true;
    }
    // The first open viewport (to make active after one is closed).
    int firstOpen() const
    {
        for (size_t k = 0; k < closed.size(); ++k)
            if (!closed[k]) return int(k);
        return 0;
    }
    // 4View: all four open, none maximized.
    void fourView()
    {
        closed.fill(false);
        maximized = -1;
    }
};

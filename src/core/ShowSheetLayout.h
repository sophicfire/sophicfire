// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SHOW-BOARD (docs/commands/presentation_board.md, section 4): where things go on the storyboard sheets of a
// presentation. Only rectangles, in millimetres from the page's top left; ShowSheetPaint.h draws them (preview and PDF).
#include <string>
#include <vector>

#include "core/RenderShow.h"

namespace dn::render {

struct SheetRect {
    double x = 0, y = 0, w = 0, h = 0;
    double right() const { return x + w; }
    double bottom() const { return y + h; }
};

struct SheetOptions {
    std::string paper = "a3";  // a4, a3, 16x9: all lying
    int perPage = 6;           // 3 (rows, the text beside the picture), 6 (3 x 2), 9 (3 x 3)
    bool sectionPages = false; // each section starts a page
    bool showTime = true, showTransition = false, showDate = true;
    std::string project;       // at the top left
    bool operator==(const SheetOptions&) const = default;
};
bool validPaper(const std::string& p);
bool validPerPage(int n);

struct SheetCell {
    int stop = 0;          // index in the show
    std::string section;   // the section's name on its first cell (and on the first cell of a page it goes on on)
    SheetRect heading;     // the line for it, above the picture (no height when the show has no sections)
    SheetRect picture;     // 16:9
    SheetRect text;        // number and title, caption, the small line
};
struct SheetPage {
    std::vector<SheetCell> cells;
};
struct SheetLayout {
    double width = 0, height = 0, margin = 0;
    double textScale = 1;  // 1 on A3
    SheetRect header, footer;
    std::vector<SheetPage> pages;
};
SheetLayout showSheetLayout(const Show& show, const SheetOptions& options);

}  // namespace dn::render

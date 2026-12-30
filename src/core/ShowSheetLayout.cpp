// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ShowSheetLayout.h"

#include <algorithm>

namespace dn::render {

bool validPaper(const std::string& p) { return p == "a4" || p == "a3" || p == "16x9"; }
bool validPerPage(int n) { return n == 3 || n == 6 || n == 9; }

SheetLayout showSheetLayout(const Show& show, const SheetOptions& o)
{
    SheetLayout out;
    if (o.paper == "a4") { out.width = 297; out.height = 210; }
    else if (o.paper == "16x9") { out.width = 338.667; out.height = 190.5; }
    else { out.width = 420; out.height = 297; }
    out.textScale = out.height > 250 ? 1.0 : 0.8;
    const double k = out.textScale;
    out.margin = 15 * k;
    const double inner = out.width - 2 * out.margin;
    out.header = {out.margin, out.margin, inner, 7 * k};
    out.footer = {out.margin, out.height - out.margin - 5 * k, inner, 5 * k};
    const double top = out.header.bottom() + 5 * k, bottom = out.footer.y - 3 * k;

    const int per = validPerPage(o.perPage) ? o.perPage : 6;
    const int cols = per == 3 ? 1 : 3, rows = per == 6 ? 2 : 3;
    const double gapX = 9 * k, gapY = 6 * k;
    const double cw = (inner - (cols - 1) * gapX) / cols, ch = (bottom - top - (rows - 1) * gapY) / rows;
    const double heading = hasSections(show) ? 6 * k : 0;

    std::string before;
    int slot = 0;
    for (int i = 0; i < int(show.stops.size()); ++i) {
        const std::string& section = show.stops[size_t(i)].section;
        const bool newSection = i == 0 || section != before;
        if (out.pages.empty() || slot == per || (o.sectionPages && newSection)) {
            out.pages.emplace_back();
            slot = 0;
        }
        const double x = out.margin + (slot % cols) * (cw + gapX), y = top + (slot / cols) * (ch + gapY);
        SheetCell c;
        c.stop = i;
        if (newSection || slot == 0) c.section = section;
        c.heading = {x, y, cw, heading};
        const double py = y + heading, ph = ch - heading;
        if (per == 3) {
            // the text beside the picture
            const double h = std::min(ph, cw * 0.55 * 9 / 16), w = h * 16 / 9;
            c.picture = {x, py, w, h};
            c.text = {x + w + 8 * k, py, cw - w - 8 * k, ph};
        } else {
            const double words = 26 * k;  // the least the text has
            const double w = std::min(cw, (ph - words) * 16 / 9), h = w * 9 / 16;
            c.picture = {x, py, w, h};
            c.text = {x, py + h + 1.5 * k, cw, ph - h - 1.5 * k};
        }
        out.pages.back().cells.push_back(std::move(c));
        before = section;
        ++slot;
    }
    return out;
}

}  // namespace dn::render

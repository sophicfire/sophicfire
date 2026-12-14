// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-C of docs/commands/node_editor_gh.md: flat pieces laid out on sheets (FlatLayout.h).
#include "core/FlatLayout.h"

#include <algorithm>
#include <cmath>

namespace dn {

namespace {

double cross(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

// The convex hull (monotone chain), counter-clockwise.
std::vector<ON_2dPoint> hull(std::vector<ON_2dPoint> p)
{
    std::sort(p.begin(), p.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    p.erase(std::unique(p.begin(), p.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x == b.x && a.y == b.y; }), p.end());
    if (p.size() < 3) return p;
    std::vector<ON_2dPoint> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    return h;
}

ON_2dPoint turned(const ON_2dPoint& p, double a) { return ON_2dPoint(p.x * std::cos(a) - p.y * std::sin(a), p.x * std::sin(a) + p.y * std::cos(a)); }

void extent(const std::vector<ON_2dPoint>& pts, double a, ON_2dPoint& lo, ON_2dPoint& hi)
{
    lo = ON_2dPoint(1e300, 1e300), hi = ON_2dPoint(-1e300, -1e300);
    for (const ON_2dPoint& p : pts) {
        const ON_2dPoint q = turned(p, a);
        lo.x = std::min(lo.x, q.x), lo.y = std::min(lo.y, q.y), hi.x = std::max(hi.x, q.x), hi.y = std::max(hi.y, q.y);
    }
}

}  // namespace

double squareTurn(const std::vector<ON_2dPoint>& pts)
{
    const std::vector<ON_2dPoint> h = hull(pts);
    if (h.size() < 3) return 0;
    double best = 0, bestArea = 1e300;
    for (size_t i = 0; i < h.size(); ++i) {
        const ON_2dVector e = h[(i + 1) % h.size()] - h[i];
        if (e.Length() <= 0) continue;
        const double a = -std::atan2(e.y, e.x);  // this edge along x
        ON_2dPoint lo, hi;
        extent(h, a, lo, hi);
        const double area = (hi.x - lo.x) * (hi.y - lo.y);
        if (area < bestArea * (1 - 1e-9)) bestArea = area, best = a;
    }
    // The long side along x.
    ON_2dPoint lo, hi;
    extent(h, best, lo, hi);
    if (hi.y - lo.y > (hi.x - lo.x) * (1 + 1e-9)) best += ON_PI / 2;
    // Keep the turn small (between -pi/2 and pi/2 where it can), so pieces that need none get none.
    while (best > ON_PI / 2 + 1e-12) best -= ON_PI;
    while (best < -ON_PI / 2 - 1e-12) best += ON_PI;
    if (std::abs(best) < 1e-12) best = 0;
    return best;
}

LayoutResult layoutFlat(const std::vector<std::vector<ON_2dPoint>>& pieces, const LayoutSettings& s)
{
    LayoutResult r;
    const double gap = std::max(s.spacing, 0.0);
    std::vector<ON_2dPoint> lo(pieces.size()), hi(pieces.size());
    double area = 0, widest = 0;
    for (size_t i = 0; i < pieces.size(); ++i) {
        LayoutPlace p;
        p.angle = s.turn && !pieces[i].empty() ? squareTurn(pieces[i]) : 0;
        if (pieces[i].empty()) lo[i] = hi[i] = ON_2dPoint(0, 0);
        else extent(pieces[i], p.angle, lo[i], hi[i]);
        p.width = hi[i].x - lo[i].x, p.height = hi[i].y - lo[i].y;
        area += (p.width + gap) * (p.height + gap);
        widest = std::max(widest, p.width);
        r.places.push_back(p);
    }
    // Without a width: about square (rows a little wider than the square root of the pieces' area).
    const double width = s.sheetWidth > 0 ? s.sheetWidth : std::max(widest + 2 * gap, 1.2 * std::sqrt(area) + gap);
    const double inner = width - 2 * gap;
    int sheet = 0;
    double x = 0, y = 0, rowH = 0, sheetUsedW = 0, sheetUsedH = 0;
    std::vector<double> sheetW, sheetH;
    auto closeSheet = [&] {
        sheetW.push_back(sheetUsedW), sheetH.push_back(sheetUsedH);
        sheetUsedW = sheetUsedH = 0;
    };
    for (size_t i = 0; i < pieces.size(); ++i) {
        LayoutPlace& p = r.places[i];
        p.tooBig = p.width > inner + 1e-9 || (s.sheetHeight > 0 && p.height > s.sheetHeight - 2 * gap + 1e-9);
        if (x > 0 && x + p.width > inner + 1e-9) {  // a new row
            y += rowH + gap;
            x = 0, rowH = 0;
        }
        if (s.sheetHeight > 0 && y > 0 && y + p.height > s.sheetHeight - 2 * gap + 1e-9) {  // a new sheet
            closeSheet();
            ++sheet;
            x = 0, y = 0, rowH = 0;
        }
        p.sheet = sheet;  // the sheet's own place is added below, once every sheet's width is known
        p.move = ON_2dVector(gap + x - lo[i].x, gap + y - lo[i].y);
        p.centre = ON_2dPoint(gap + x + p.width / 2, gap + y + p.height / 2);
        x += p.width + gap;
        rowH = std::max(rowH, p.height);
        sheetUsedW = std::max(sheetUsedW, x + gap);
        sheetUsedH = std::max(sheetUsedH, y + rowH + 2 * gap);
    }
    closeSheet();
    // Sheets side by side, two spacings apart.
    std::vector<double> sheetX(sheetW.size(), 0);
    for (size_t k = 0; k < sheetW.size(); ++k) {
        const double w = s.sheetWidth > 0 ? s.sheetWidth : sheetW[k];
        const double h = s.sheetHeight > 0 ? s.sheetHeight : sheetH[k];
        if (k > 0) sheetX[k] = sheetX[k - 1] + (s.sheetWidth > 0 ? s.sheetWidth : sheetW[k - 1]) + 2 * gap;
        r.sheets.push_back(ON_BoundingBox(ON_3dPoint(sheetX[k], 0, 0), ON_3dPoint(sheetX[k] + w, h, 0)));
    }
    for (LayoutPlace& p : r.places) {
        p.move.x += sheetX[size_t(p.sheet)];
        p.centre.x += sheetX[size_t(p.sheet)];
    }
    return r;
}

}  // namespace dn

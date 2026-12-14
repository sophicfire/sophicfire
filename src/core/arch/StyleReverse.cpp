// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49F: a style read back from a facade (StyleReverse.h). Our own simple image reading: the wall's colour, what
// differs from it in connected pieces, rows and columns of those pieces.
#include "core/arch/StyleReverse.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

#include "core/arch/ArchStylePhrase.h"

namespace dn::arch::style {

namespace {

double median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

std::string fmt(double v, int digits = 2)
{
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(digits);
    o << v;
    std::string s = o.str();
    while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.')) {
        const bool dot = s.back() == '.';
        s.pop_back();
        if (dot) break;
    }
    return s;
}

int colourDistance(const unsigned char* a, const unsigned char* b) { return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]); }

// Groups of values within `tol` of the group's first, in order; each group's mean.
std::vector<double> clusters(std::vector<double> v, double tol)
{
    std::sort(v.begin(), v.end());
    std::vector<double> out;
    std::vector<double> cur;
    for (double x : v) {
        if (!cur.empty() && x - cur.front() > tol) {
            out.push_back(std::accumulate(cur.begin(), cur.end(), 0.0) / double(cur.size()));
            cur.clear();
        }
        cur.push_back(x);
    }
    if (!cur.empty()) out.push_back(std::accumulate(cur.begin(), cur.end(), 0.0) / double(cur.size()));
    return out;
}

double spacing(const std::vector<double>& centres)
{
    std::vector<double> d;
    for (size_t i = 1; i < centres.size(); ++i) d.push_back(centres[i] - centres[i - 1]);
    return median(d);
}

}  // namespace

FacadeRead readFacade(const Raster& img, const FacadeOptions& o)
{
    FacadeRead r;
    if (img.w < 16 || img.h < 16 || img.rgb.size() < size_t(img.w) * size_t(img.h) * 3) return r.why = "the image is empty or too small", r;
    auto px = [&](int x, int y) { return &img.rgb[(size_t(y) * size_t(img.w) + size_t(x)) * 3]; };
    int x0 = o.box[0], y0 = o.box[1], x1 = o.box[2], y1 = o.box[3];
    const bool given = x0 >= 0 && y0 >= 0 && x1 > x0 && y1 > y0;
    if (given) {
        x0 = std::clamp(x0, 0, img.w - 1), x1 = std::clamp(x1, x0 + 1, img.w);
        y0 = std::clamp(y0, 0, img.h - 1), y1 = std::clamp(y1, y0 + 1, img.h);
    } else {
        // The background, row by row (a viewport's sky is a gradient): the median colour of a strip near the right
        // edge (the left has a viewport's name and axes); the building: what differs from it.
        std::vector<int> rowW(size_t(img.h), 0), colH(size_t(img.w), 0);
        std::vector<int> rowL(size_t(img.h), img.w), rowR(size_t(img.h), -1);
        const int s0 = int(0.94 * img.w), s1 = std::max(s0 + 1, int(0.985 * img.w));
        for (int y = 0; y < img.h; ++y) {
            unsigned char bgc[3];
            for (int ch = 0; ch < 3; ++ch) {
                std::vector<double> v;
                for (int x = s0; x < s1; ++x) v.push_back(px(x, y)[ch]);
                bgc[ch] = (unsigned char)median(v);
            }
            for (int x = 0; x < img.w; ++x)
                if (colourDistance(px(x, y), bgc) > 48) {
                    ++rowW[size_t(y)], ++colH[size_t(x)];
                    rowL[size_t(y)] = std::min(rowL[size_t(y)], x), rowR[size_t(y)] = std::max(rowR[size_t(y)], x);
                }
        }
        // a row of the building is wider than a view's name or its axes icon
        const int minRow = std::max(3, int(0.08 * img.w)), minCol = std::max(3, img.h / 100);
        y0 = -1, y1 = -1, x0 = -1, x1 = -1;
        for (int y = 0; y < img.h; ++y)
            if (rowW[size_t(y)] >= minRow) y1 = y + 1, y0 = y0 < 0 ? y : y0;
        for (int x = 0; x < img.w; ++x)
            if (colH[size_t(x)] >= minCol) x1 = x + 1, x0 = x0 < 0 ? x : x0;
        if (y0 < 0 || x0 < 0) return r.why = "nothing on the image differs from its background", r;
        // The roof: rows near the top whose extent is clearly narrower than the wall's (a pitched roof's end) or that
        // stand above the first row as wide as the wall.
        int widest = 0;
        for (int y = y0; y < y1; ++y) widest = std::max(widest, rowR[size_t(y)] - rowL[size_t(y)] + 1);
        int wallTop = y0;
        for (int y = y0; y < y1; ++y)
            if (rowR[size_t(y)] - rowL[size_t(y)] + 1 >= int(0.9 * widest)) {
                wallTop = y;
                break;
            }
        // the wall is the widest steady stretch: a roof's eaves that stand out are as wide as or wider than it, so
        // look for where the extent settles to what most rows below have
        std::vector<double> widths;
        for (int y = wallTop; y < y1; ++y) widths.push_back(rowR[size_t(y)] - rowL[size_t(y)] + 1);
        const double wallWidth = median(widths);
        int settle = wallTop;
        for (int y = wallTop; y < y1; ++y)
            if (std::fabs(rowR[size_t(y)] - rowL[size_t(y)] + 1 - wallWidth) <= std::max(2.0, 0.015 * wallWidth)) {
                settle = y;
                break;
            }
        if (wallTop > y0 + 2 || settle > wallTop + 2) {
            r.roofTop = y0;
            r.roofNarrows = wallTop > y0 + 2;
            wallTop = settle;
        }
        // the wall's sides: the median extent of the wall rows
        std::vector<double> ls, rs;
        for (int y = wallTop; y < y1; ++y) ls.push_back(rowL[size_t(y)]), rs.push_back(rowR[size_t(y)]);
        x0 = int(median(ls)), x1 = int(median(rs)) + 1;
        y0 = wallTop;
        if (r.roofTop >= 0) r.notes.push_back("a roof stands above the wall (" + std::to_string(y0 - r.roofTop) + " px" + (r.roofNarrows ? ", narrowing upward: pitched" : "") + ")");
    }
    r.wall[0] = x0, r.wall[1] = y0, r.wall[2] = x1, r.wall[3] = y1;
    const int W = x1 - x0, H = y1 - y0;
    if (W < 12 || H < 12) return r.why = "the wall is too small on the image (" + std::to_string(W) + " x " + std::to_string(H) + " px)", r;

    // The wall's colour: the most common inside (a coarse histogram), averaged over the pixels in that bin.
    std::map<int, std::array<long, 4>> hist;
    for (int y = y0; y < y1; y += 1)
        for (int x = x0; x < x1; x += 1) {
            const unsigned char* p = px(x, y);
            auto& h = hist[(p[0] / 24) * 4096 + (p[1] / 24) * 64 + p[2] / 24];
            h[0] += p[0], h[1] += p[1], h[2] += p[2], ++h[3];
        }
    const auto top = std::max_element(hist.begin(), hist.end(), [](auto& a, auto& b) { return a.second[3] < b.second[3]; });
    const unsigned char wallc[3] = {(unsigned char)(top->second[0] / top->second[3]), (unsigned char)(top->second[1] / top->second[3]),
                                    (unsigned char)(top->second[2] / top->second[3])};
    const double wallShare = double(top->second[3]) / double(W * H);
    if (wallShare < 0.2) r.notes.push_back("the wall has no clear single colour (" + fmt(100 * wallShare, 0) + "% of it in the commonest): openings may be read poorly");

    // What differs from the wall, in connected pieces.
    std::vector<unsigned char> mask(size_t(W) * size_t(H), 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) mask[size_t(y) * size_t(W) + size_t(x)] = colourDistance(px(x0 + x, y0 + y), wallc) > 70;
    // Thin bands right across the wall (string courses, cornices, a plinth's top) and right up it (pilasters, quoins)
    // join the openings into one piece: taken out. A thick band (a ribbon window) stays.
    auto clearBands = [&](bool rows) {
        const int n = rows ? H : W, len = rows ? W : H;
        const int thin = std::max(2, int(0.05 * (rows ? H : W)));
        std::vector<char> full(size_t(n), 0);
        for (int i = 0; i < n; ++i) {
            int c = 0;
            for (int k = 0; k < len; ++k) c += mask[rows ? size_t(i) * size_t(W) + size_t(k) : size_t(k) * size_t(W) + size_t(i)];
            full[size_t(i)] = c > 0.85 * len;
        }
        for (int i = 0; i < n;) {
            if (!full[size_t(i)]) {
                ++i;
                continue;
            }
            int j = i;
            while (j < n && full[size_t(j)]) ++j;
            if (j - i <= thin)
                for (int a = i; a < j; ++a)
                    for (int k = 0; k < len; ++k) mask[rows ? size_t(a) * size_t(W) + size_t(k) : size_t(k) * size_t(W) + size_t(a)] = 0;
            i = j;
        }
    };
    clearBands(true);
    clearBands(false);
    std::vector<int> label(mask.size(), -1);
    struct Piece {
        int x0, y0, x1, y1;
        long n;
    };
    std::vector<Piece> pieces;
    std::vector<int> stack;
    for (int s = 0; s < int(mask.size()); ++s) {
        if (!mask[size_t(s)] || label[size_t(s)] >= 0) continue;
        Piece p{W, H, -1, -1, 0};
        const int id = int(pieces.size());
        stack.push_back(s);
        label[size_t(s)] = id;
        while (!stack.empty()) {
            const int c = stack.back();
            stack.pop_back();
            const int cx = c % W, cy = c / W;
            p.x0 = std::min(p.x0, cx), p.y0 = std::min(p.y0, cy), p.x1 = std::max(p.x1, cx + 1), p.y1 = std::max(p.y1, cy + 1);
            ++p.n;
            const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (const auto& d : nb) {
                const int nx = cx + d[0], ny = cy + d[1];
                if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                const int k = ny * W + nx;
                if (mask[size_t(k)] && label[size_t(k)] < 0) label[size_t(k)] = id, stack.push_back(k);
            }
        }
        pieces.push_back(p);
    }
    // Openings: pieces of a window's size. Not the lines along the wall's edges or across it (storey lines, the outline),
    // not specks; a band across most of the width is kept when it is filled (a ribbon window).
    std::vector<Piece> keep;
    for (const Piece& p : pieces) {
        const int pw = p.x1 - p.x0, ph = p.y1 - p.y0;
        const double fill = double(p.n) / double(std::max(1, pw * ph));
        if (pw < std::max(3, W / 120) || ph < std::max(3, H / 80)) continue;
        if (double(pw) * ph < 0.0008 * W * H) continue;
        if (ph > 0.6 * H) continue;
        if (pw > 0.6 * W && !(ph <= 0.35 * H && fill > 0.35)) continue;
        keep.push_back(p);
    }
    // Pieces in one opening (a frame and its glass read apart): pieces inside another's box are one with it.
    std::sort(keep.begin(), keep.end(), [](const Piece& a, const Piece& b) { return (a.x1 - a.x0) * (a.y1 - a.y0) > (b.x1 - b.x0) * (b.y1 - b.y0); });
    std::vector<Piece> openings;
    for (const Piece& p : keep) {
        bool inside = false;
        for (const Piece& q : openings)
            if (p.x0 >= q.x0 - 1 && p.x1 <= q.x1 + 1 && p.y0 >= q.y0 - 1 && p.y1 <= q.y1 + 1) inside = true;
        if (!inside) openings.push_back(p);
    }
    // The typical opening: pieces far smaller than the median (a handle, a sign) or that stand alone in size are left
    // out when most are alike.
    std::vector<double> areas;
    for (const Piece& p : openings) areas.push_back(double(p.x1 - p.x0) * (p.y1 - p.y0));
    const double ma = median(areas);
    openings.erase(std::remove_if(openings.begin(), openings.end(), [&](const Piece& p) { return double(p.x1 - p.x0) * (p.y1 - p.y0) < 0.2 * ma; }),
                   openings.end());
    // An opening is its glass: a piece's commonest colour (a frame, a pediment or a sill round it, in another colour,
    // left out), when that covers enough of it.
    for (Piece& p : openings) {
        std::map<int, std::array<long, 4>> h;
        for (int y = p.y0; y < p.y1; ++y)
            for (int x = p.x0; x < p.x1; ++x) {
                if (!mask[size_t(y) * size_t(W) + size_t(x)]) continue;
                const unsigned char* c = px(x0 + x, y0 + y);
                auto& b = h[(c[0] / 24) * 4096 + (c[1] / 24) * 64 + c[2] / 24];
                b[0] += c[0], b[1] += c[1], b[2] += c[2], ++b[3];
            }
        if (h.empty()) continue;
        const auto best = std::max_element(h.begin(), h.end(), [](auto& a, auto& b) { return a.second[3] < b.second[3]; });
        const unsigned char gc[3] = {(unsigned char)(best->second[0] / best->second[3]), (unsigned char)(best->second[1] / best->second[3]),
                                     (unsigned char)(best->second[2] / best->second[3])};
        Piece q{p.x1, p.y1, p.x0 - 1, p.y0 - 1, 0};
        for (int y = p.y0; y < p.y1; ++y)
            for (int x = p.x0; x < p.x1; ++x)
                if (mask[size_t(y) * size_t(W) + size_t(x)] && colourDistance(px(x0 + x, y0 + y), gc) < 60)
                    q.x0 = std::min(q.x0, x), q.y0 = std::min(q.y0, y), q.x1 = std::max(q.x1, x + 1), q.y1 = std::max(q.y1, y + 1), ++q.n;
        if (q.n <= 0 || double(q.x1 - q.x0) * (q.y1 - q.y0) < 0.3 * double(p.x1 - p.x0) * (p.y1 - p.y0)) continue;
        // and its frame: the rows and columns right round the glass that are (nearly) whole
        auto rowFull = [&](int y, int a, int b) {
            int c = 0;
            for (int x = a; x < b; ++x) c += mask[size_t(y) * size_t(W) + size_t(x)];
            return c >= 0.9 * (b - a);
        };
        auto colFull = [&](int x, int a, int b) {
            int c = 0;
            for (int y = a; y < b; ++y) c += mask[size_t(y) * size_t(W) + size_t(x)];
            return c >= 0.9 * (b - a);
        };
        for (bool grew = true; grew;) {
            grew = false;
            if (q.x0 > p.x0 && colFull(q.x0 - 1, q.y0, q.y1)) --q.x0, grew = true;
            if (q.x1 < p.x1 && colFull(q.x1, q.y0, q.y1)) ++q.x1, grew = true;
            if (q.y0 > p.y0 && rowFull(q.y0 - 1, q.x0, q.x1)) --q.y0, grew = true;
            if (q.y1 < p.y1 && rowFull(q.y1, q.x0, q.x1)) ++q.y1, grew = true;
        }
        p = q;
    }
    if (openings.empty()) return r.why ="no openings found on the wall (it reads as one colour): give box= round the wall, or the openings yourself (rects=)", r;
    for (const Piece& p : openings) {
        proportion::Rect q;
        q.kind = "opening";
        q.x0 = x0 + p.x0, q.y0 = y0 + p.y0, q.x1 = x0 + p.x1, q.y1 = y0 + p.y1;
        r.openings.push_back(q);
    }

    // The scale.
    std::vector<double> rowsY;
    for (const auto& q : r.openings) rowsY.push_back(0.5 * (q.y0 + q.y1));
    std::vector<double> hs;
    for (const auto& q : r.openings) hs.push_back(q.y1 - q.y0);
    const std::vector<double> rowCentres = clusters(rowsY, 0.35 * median(hs));
    const double rowStep = rowCentres.size() > 1 ? spacing(rowCentres) : 0;
    if (o.metresPerPixel > 0) r.metresPerPixel = o.metresPerPixel, r.scaleFrom = "given";
    else if (o.height > 0) r.metresPerPixel = o.height / H, r.scaleFrom = "height";
    else if (o.width > 0) r.metresPerPixel = o.width / W, r.scaleFrom = "width";
    else if (o.storeys > 0) r.metresPerPixel = 3.2 * o.storeys / H, r.scaleFrom = "storeys";
    else if (rowStep > 0) r.metresPerPixel = 3.2 / rowStep, r.scaleFrom = "guess";
    else r.metresPerPixel = 3.2 / std::max(1.0, double(H)), r.scaleFrom = "guess";
    if (r.scaleFrom == "guess")
        r.notes.push_back("GUESS: no scale given, a storey taken as 3.2 m (give known={\"height\": H} or storeys=N for true lengths; the "
                          "ratios do not depend on it)");

    // The layout in metres, y up, from the wall's lower left.
    proportion::Layout& L = r.layout;
    L.metersPerUnit = 1;
    L.source = "reference image facade";
    const double m = r.metresPerPixel;
    proportion::Rect wall;
    wall.kind = "outline", wall.name = "wall";
    wall.x0 = 0, wall.y0 = 0, wall.x1 = W * m, wall.y1 = H * m;
    L.rects.push_back(wall);
    int i = 0;
    for (const auto& q : r.openings) {
        proportion::Rect a;
        a.kind = "opening";
        a.name = "W" + std::to_string(++i);
        a.x0 = (q.x0 - x0) * m, a.x1 = (q.x1 - x0) * m;
        a.y0 = (y1 - q.y1) * m, a.y1 = (y1 - q.y0) * m;
        L.rects.push_back(a);
    }
    r.ok = true;
    return r;
}

Measured measure(const proportion::Layout& layout, bool roofNarrows)
{
    Measured m;
    const proportion::Rect* wall = nullptr;
    std::vector<const proportion::Rect*> ops;
    for (const auto& q : layout.rects) {
        if (q.kind == "outline" && !wall) wall = &q;
        if (q.kind == "opening") ops.push_back(&q);
    }
    const double mpu = layout.metersPerUnit > 0 ? layout.metersPerUnit : 1;
    proportion::Rect box;
    if (wall) box = *wall;
    else if (!ops.empty()) {
        box.x0 = box.y0 = 1e300, box.x1 = box.y1 = -1e300;
        for (auto* q : ops) box.x0 = std::min(box.x0, q->x0), box.y0 = std::min(box.y0, q->y0), box.x1 = std::max(box.x1, q->x1), box.y1 = std::max(box.y1, q->y1);
    }
    const double W = box.w() * mpu, H = box.h() * mpu;
    if (ops.empty() || W <= 0 || H <= 0) {
        m.notes.push_back("no openings to measure");
        return m;
    }
    std::vector<double> ws, hs, cx, cy;
    double area = 0;
    for (auto* q : ops) {
        ws.push_back(q->w() * mpu), hs.push_back(q->h() * mpu);
        cx.push_back((0.5 * (q->x0 + q->x1) - box.x0) * mpu), cy.push_back((0.5 * (q->y0 + q->y1) - box.y0) * mpu);
        area += q->w() * q->h() * mpu * mpu;
    }
    const double mw = median(ws), mh = median(hs);
    const auto rows = clusters(cy, 0.35 * mh), cols = clusters(cx, 0.35 * mw);
    m.rows = int(rows.size()), m.columns = int(cols.size());
    m.windowRatio = std::clamp(area / (W * H), 0.0, 1.0);
    m.windowShape = mw > 0 ? mh / mw : 0;
    // Storeys: the rows' spacing; the ground storey whatever is left below.
    m.storey = rows.size() > 1 ? spacing(rows) : 0;
    if (m.storey <= 0) {
        m.storey = std::min(H, 3.2);
        m.notes.push_back("one row of openings: the storey height is not read from the picture");
    }
    m.storeys = std::max(1, int(std::lround(H / m.storey)));
    if (rows.size() > 1 && m.storeys > 1) {
        m.ground = H - (m.storeys - 1) * m.storey;
        if (m.ground < 0.7 * m.storey) m.storeys -= 1, m.ground = H - (m.storeys - 1) * m.storey;
        m.tallGround = m.ground > 1.18 * m.storey;
    } else {
        m.ground = m.storey;
    }
    // Bays: the columns' spacing (a column of openings in each bay); a ribbon or a curtain wall: none to read.
    const bool bands = mw > 0.55 * W;
    m.bay = cols.size() > 1 ? spacing(cols) : (bands ? 0 : W);
    m.bays = m.bay > 0 ? std::max(1, int(std::lround(W / m.bay))) : 0;
    if (bands) m.window = "ribbon";
    else if (m.windowRatio > 0.62) m.window = "curtain";
    else if (mh > 0.72 * m.storey) m.window = "french";
    else m.window = "punched";
    if (m.window == "ribbon" && m.windowRatio > 0.62) m.window = "curtain";
    // The axis: the openings mirrored about the middle land on openings.
    int mirrored = 0;
    for (size_t i = 0; i < cx.size(); ++i) {
        const double mx = W - cx[i];
        for (size_t j = 0; j < cx.size(); ++j)
            if (std::fabs(cx[j] - mx) < 0.3 * mw && std::fabs(cy[j] - cy[i]) < 0.3 * mh && std::fabs(ws[j] - ws[i]) < 0.25 * mw) {
                ++mirrored;
                break;
            }
    }
    m.symmetric = !cx.empty() && mirrored >= int(std::ceil(0.85 * double(cx.size())));
    // Openings above each other: every opening's middle near a column's.
    int aligned = 0;
    for (double x : cx)
        for (double c : cols)
            if (std::fabs(x - c) < 0.2 * mw) {
                ++aligned;
                break;
            }
    m.verticalAlign = rows.size() > 1 && aligned == int(cx.size()) && cols.size() * rows.size() >= cx.size();
    m.roof = roofNarrows ? "pitched" : "";
    // 48B: the ratios the openings and the wall follow (shapes and equal steps), no baseline (it is a reading, not a test).
    proportion::Options po;
    po.trials = 0;
    const proportion::Analysis a = proportion::analyze(layout, po);
    static const std::set<std::string> known = {"golden", "root2", "root3", "1:1", "1:2", "2:3", "3:5", "3:4", "whole", "ad-quadratum", "ad-triangulum",
                                                "regulating-lines", "figure-series", "modulor", "cai-fen", "tatami"};
    for (const auto& rel : a.relations) {
        if (rel.kind != "shape" && rel.kind != "ratio" && rel.kind != "diagonal") continue;
        for (const std::string& sys : rel.systems) {
            std::string id = sys;
            if (sys == "whole" && known.count(rel.target)) id = rel.target;
            if (known.count(id) && std::find(m.ratios.begin(), m.ratios.end(), id) == m.ratios.end()) m.ratios.push_back(id);
        }
        if (m.ratios.size() >= 3) break;
    }
    return m;
}

namespace {

double styleNum(const Json& s, const char* layer, const char* f, double fb) { return number(s, layer, f, fb); }

}  // namespace

bool styleFromFacade(const Measured& m, const std::string& words, const std::string& id, ReverseResult& out, std::string& why)
{
    out = ReverseResult{};
    out.m = m;
    if (m.rows == 0) return why = "nothing measured (no openings)", false;
    const Reading said = readPhrase(words);
    // The nearest styles by the numbers (and the words: a style the words name comes first).
    struct Cand {
        std::string id;
        double d;
        std::string why;
    };
    std::vector<Cand> cands;
    for (const std::string& sid : allIds()) {
        Json s;
        std::string w;
        if (!resolve(sid, s, w)) continue;
        const double bay = styleNum(s, "proportion", "bay", 3.6), storey = styleNum(s, "proportion", "typical_height", 3.0),
                     ratio = styleNum(s, "composition", "window_ratio", 0.35), shape = styleNum(s, "proportion", "window_shape", 1.4);
        std::string win = text(s, "composition", "window", "punched");
        if (win == "auto") win = "punched";
        const bool sym = s.get("composition") && s.get("composition")->flag("symmetry", false);
        const std::string roof = text(s, "roof", "type", "flat");
        double d = 0;
        std::string why2;
        if (m.bay > 0) d += 1.2 * std::fabs(std::log(m.bay / bay));
        d += 1.0 * std::fabs(std::log(m.storey / storey));
        d += 3.0 * std::fabs(m.windowRatio - ratio);
        if (m.window == "punched") d += 0.5 * std::fabs(std::log(std::max(0.2, m.windowShape) / shape));
        if (win.find(m.window) == std::string::npos) d += 0.7;
        if (sym != m.symmetric) d += 0.4;
        if (m.roof == "pitched" && roof == "flat") d += 0.6;
        if (m.roof.empty() && roof != "flat" && roof != "flat-top") d += 0.15;
        const Json* ch = s.get("_chain");
        d += 0.02 * double(ch && ch->isArray() ? ch->items.size() : 0);  // a movement before the architects under it, on a tie
        if (sid == "neutral") d += 0.3;
        for (const auto& p : said.parts)
            if (p.id == sid) d -= 2.0;
        why2 = "bay " + fmt(bay) + " m, storey " + fmt(storey) + " m, windows " + fmt(100 * ratio, 0) + "% " + win + (sym ? ", axis" : "") + ", roof " + roof;
        cands.push_back({sid, d, why2});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
    for (size_t i = 0; i < cands.size() && i < 5; ++i) out.nearest.push_back({cands[i].id, cands[i].why});
    const std::string parent = cands.empty() ? std::string("neutral") : cands.front().id;

    // The style: the parent and what was measured.
    Json s = Json::object();
    std::string sid = id.empty() ? std::string("from-image") : id;
    s.set("id", Json::string(sid));
    s.set("parent", Json::string(parent));
    Json about = Json::object();
    about.set("name", Json::string("Read from an image (near " + parent + ")"));
    about.set("name_zh", Json::string("从图上反推（接近 " + parent + "）"));
    const std::string sum = std::to_string(m.storeys) + " storeys of " + fmt(m.storey) + " m" + (m.tallGround ? " over a " + fmt(m.ground) + " m ground storey" : "") +
                            (m.bay > 0 ? ", bays of " + fmt(m.bay) + " m" : "") + ", " + m.window + " windows " + fmt(100 * m.windowRatio, 0) + "% of the wall" +
                            (m.symmetric ? ", on an axis" : "");
    about.set("summary", Json::string("Read from a facade picture: " + sum + "."));
    out.report = sum;
    s.set("about", about);
    Json prop = Json::object();
    if (m.bay > 0) prop.set("bay", Json::number(std::clamp(std::round(m.bay * 100) / 100, 1.2, 40.0)));  // card 74C7: bays up to 40 m
    prop.set("typical_height", Json::number(std::clamp(std::round(m.storey * 100) / 100, 2.2, 30.0)));
    prop.set("ground_height", Json::number(std::clamp(std::round(m.ground * 100) / 100, 2.2, 30.0)));
    if (m.window == "punched" && m.windowShape > 0) prop.set("window_shape", Json::number(std::clamp(std::round(m.windowShape * 100) / 100, 0.3, 4.0)));
    if (!m.ratios.empty()) {
        Json rs = Json::array();
        for (const auto& r : m.ratios) rs.push(Json::string(r));
        prop.set("ratios", rs);
    }
    if (m.symmetric && m.bays % 2 == 1) prop.set("bay_rule", Json::string("odd"));
    s.set("proportion", prop);
    Json comp = Json::object();
    comp.set("window", Json::string(m.window));
    comp.set("window_ratio", Json::number(std::clamp(std::round(m.windowRatio * 100) / 100, 0.05, 0.95)));
    comp.set("symmetry", Json::boolean(m.symmetric));
    comp.set("vertical_align", Json::boolean(m.verticalAlign));
    if (m.tallGround) comp.set("base_storeys", Json::number(1));
    s.set("composition", comp);
    if (m.roof == "pitched") {
        Json pr;
        if (resolve(parent, pr, why) && (text(pr, "roof", "type", "flat") == "flat" || text(pr, "roof", "type", "flat") == "flat-top")) {
            Json roof = Json::object();
            roof.set("type", Json::string("gable"));
            roof.set("pitch", Json::number(30));
            s.set("roof", roof);
        }
    }
    // The words' changes over it ("pitched roof", "red brick").
    for (const auto& c : said.changes) {
        Json layer = s.get(c.layer) && s.get(c.layer)->isObject() ? *s.get(c.layer) : Json::object();
        if (c.op == "set") layer.set(c.field, c.value);
        s.set(c.layer, layer);
    }
    Json whole;
    if (!resolve(json::write(s), whole, why)) return false;
    out.style = s;
    return true;
}

}  // namespace dn::arch::style

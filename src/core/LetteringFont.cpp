// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F: our own monoline stroke font for name pendants and name rings (see core/Lettering.h). Each letter is drawn
// as centre lines on a grid where the capital height is 1, an "x" is 0.6 high and descenders go to -0.33: straight
// runs (L), smooth runs through points (S), circle arcs (A cx,cy,r,from,to in degrees) and ellipse arcs
// (E cx,cy,rx,ry,from,to), and dots (D x,y). A Script line leans the letters and joins each letter's last stroke to the
// next one's first with a connecting stroke, as joined handwriting is. The shapes are plain geometric letters drawn
// for this card, not taken from any typeface.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>

#include "core/Lettering.h"

namespace dn::lettering {

namespace {

struct Glyph {
    double advance = 0.6;
    const char* strokes = "";
    // The point a joining stroke leaves from / arrives at (NaN: the end of the last stroke / start of the first).
    double exitX = NAN, exitY = NAN, entryX = NAN, entryY = NAN;
    bool joins = true;  // takes part in Script joins
};

const std::map<char, Glyph>& glyphs()
{
    static const std::map<char, Glyph> g = {
        // lower case (x height 0.6, bowls round (0.32, 0.3) of radius 0.28)
        {'a', {0.78, "L A0.32,0.3,0.28,100,460 | S 0.6,0.58 0.6,0.14 0.64,0.03 0.74,0.03"}},
        {'b', {0.72, "L 0.07,1.0 0.07,0.0 | L A0.35,0.3,0.28,180,525", 0.63, 0.3}},
        {'c', {0.66, "L A0.32,0.3,0.28,100,305 | L A0.32,0.3,0.28,100,55", 0.48, 0.07}},
        {'d', {0.78, "L A0.32,0.3,0.28,100,460 | S 0.6,1.0 0.6,0.14 0.64,0.03 0.74,0.03"}},
        {'e', {0.66, "L 0.07,0.31 0.58,0.31 A0.32,0.3,0.27,5,315"}},
        {'f', {0.5, "S 0.52,0.92 0.4,1.0 0.28,0.94 0.25,0.78 0.25,-0.0 | L 0.07,0.6 0.46,0.6"}},
        {'g', {0.74, "L A0.32,0.3,0.28,100,460 | S 0.6,0.6 0.6,-0.17 0.48,-0.31 0.26,-0.33 0.1,-0.25", 0.6, 0.02}},
        {'h', {0.76, "L 0.07,1.0 0.07,0 | S 0.07,0.38 0.22,0.57 0.4,0.6 0.54,0.52 0.57,0.32 0.57,0.12 0.61,0.03 0.71,0.03"}},
        {'i', {0.34, "D 0.13,0.83 | S 0.13,0.6 0.13,0.14 0.17,0.03 0.27,0.03"}},
        {'j', {0.36, "D 0.23,0.83 | S 0.23,0.6 0.23,-0.17 0.13,-0.31 -0.03,-0.31", 0.23, 0.02}},
        {'k', {0.68, "L 0.07,1.0 0.07,0 | L 0.5,0.6 0.07,0.25 | S 0.2,0.36 0.43,0.07 0.53,0.02 0.63,0.03"}},
        {'l', {0.34, "S 0.13,1.0 0.13,0.14 0.17,0.03 0.27,0.03"}},
        {'m', {1.02, "L 0.07,0.6 0.07,0 | S 0.07,0.4 0.19,0.57 0.31,0.6 0.43,0.52 0.45,0.35 0.45,0 | "
                     "S 0.45,0.4 0.57,0.57 0.69,0.6 0.81,0.52 0.83,0.32 0.83,0.12 0.87,0.03 0.97,0.03"}},
        {'n', {0.76, "L 0.07,0.6 0.07,0 | S 0.07,0.4 0.21,0.57 0.37,0.6 0.51,0.52 0.55,0.32 0.55,0.12 0.59,0.03 0.69,0.03"}},
        {'o', {0.66, "L A0.32,0.3,0.28,90,450"}},
        {'p', {0.72, "L 0.07,0.6 0.07,-0.33 | L A0.35,0.3,0.28,180,525", 0.63, 0.3}},
        {'q', {0.72, "L A0.32,0.3,0.28,100,460 | L 0.6,0.6 0.6,-0.33", 0.6, 0.02}},
        {'r', {0.52, "L 0.07,0.6 0.07,0 | S 0.07,0.36 0.19,0.54 0.33,0.6 0.47,0.56"}},
        {'s', {0.6, "S 0.5,0.52 0.4,0.6 0.24,0.6 0.11,0.52 0.11,0.41 0.23,0.33 0.42,0.27 0.52,0.17 0.5,0.06 0.36,0 0.18,0 0.06,0.08", 0.52, 0.17}},
        {'t', {0.52, "S 0.23,0.92 0.23,0.13 0.27,0.03 0.37,0.0 0.47,0.05 | L 0.05,0.6 0.45,0.6", NAN, NAN, NAN, NAN}},
        {'u', {0.76, "S 0.07,0.6 0.07,0.25 0.15,0.05 0.31,0 0.47,0.06 0.55,0.25 | S 0.56,0.6 0.56,0.12 0.6,0.03 0.7,0.03"}},
        {'v', {0.62, "L 0.04,0.6 0.31,0.0 0.58,0.6"}},
        {'w', {0.86, "L 0.04,0.6 0.23,0.0 0.43,0.5 0.63,0.0 0.82,0.6"}},
        {'x', {0.62, "L 0.55,0.6 0.07,0 | L 0.07,0.6 0.55,0"}},
        {'y', {0.74, "S 0.07,0.6 0.07,0.25 0.15,0.05 0.31,0 0.47,0.06 0.55,0.25 | S 0.56,0.6 0.56,-0.17 0.44,-0.31 0.22,-0.33 0.06,-0.25", 0.56, 0.02}},
        {'z', {0.64, "L 0.07,0.6 0.55,0.6 0.07,0.0 0.57,0.0"}},
        // capitals (height 1)
        {'A', {0.76, "L 0.17,0.36 0.57,0.36 | L 0.04,0 0.37,1.0 0.7,0"}},
        {'B', {0.78, "L 0.08,0 0.08,1.0 0.4,1.0 A0.4,0.76,0.24,90,-90 0.08,0.52 0.44,0.52 A0.44,0.26,0.26,90,-90 0.08,0", 0.56, 0.06}},
        {'C', {0.92, "L A0.52,0.5,0.47,45,315"}},
        {'D', {0.94, "L 0.08,0 0.08,1.0 0.4,1.0 A0.4,0.52,0.48,90,0 A0.4,0.48,0.48,0,-90 0.08,0", 0.66, 0.06}},
        {'E', {0.72, "L 0.08,0.52 0.52,0.52 | L 0.64,1.0 0.08,1.0 0.08,0 0.66,0"}},
        {'F', {0.68, "L 0.64,1.0 0.08,1.0 0.08,0 | L 0.08,0.52 0.52,0.52"}},
        {'G', {1.0, "L A0.52,0.5,0.47,45,360 0.99,0.42 0.62,0.42"}},
        {'H', {0.82, "L 0.08,1.0 0.08,0 | L 0.72,1.0 0.72,0 | L 0.08,0.52 0.72,0.52", 0.72, 0.05}},
        {'I', {0.26, "L 0.11,1.0 0.11,0"}},
        {'J', {0.62, "S 0.52,1.0 0.52,0.26 0.44,0.07 0.28,0 0.12,0.06 0.05,0.2", 0.52, 0.3}},
        {'K', {0.76, "L 0.08,1.0 0.08,0 | L 0.68,1.0 0.08,0.4 | L 0.27,0.59 0.72,0"}},
        {'L', {0.66, "L 0.08,1.0 0.08,0 0.62,0"}},
        {'M', {1.0, "L 0.08,0 0.12,1.0 0.49,0.2 0.86,1.0 0.9,0"}},
        {'N', {0.84, "L 0.08,0 0.08,1.0 0.74,0 0.74,1.0", 0.74, 0.05}},
        {'O', {1.06, "L A0.53,0.5,0.47,90,450"}},
        {'P', {0.76, "L 0.08,0 0.08,1.0 0.43,1.0 A0.43,0.74,0.26,90,-90 0.08,0.48", 0.12, 0.03}},
        {'Q', {1.06, "L A0.53,0.5,0.47,90,450 | L 0.64,0.2 0.96,-0.08"}},
        {'R', {0.78, "L 0.08,0 0.08,1.0 0.43,1.0 A0.43,0.74,0.26,90,-90 0.08,0.48 | L 0.37,0.48 0.72,0"}},
        {'S', {0.78, "S 0.7,0.86 0.52,1.0 0.31,1.0 0.13,0.9 0.11,0.72 0.25,0.58 0.51,0.48 0.69,0.36 0.71,0.18 0.57,0.02 0.35,0 0.15,0.06 0.05,0.16"}},
        {'T', {0.78, "L 0.04,1.0 0.74,1.0 | L 0.39,1.0 0.39,0"}},
        {'U', {0.82, "S 0.08,1.0 0.08,0.36 0.16,0.1 0.41,0 0.66,0.1 0.74,0.36 0.74,1.0", 0.74, 0.3}},
        {'V', {0.78, "L 0.03,1.0 0.39,0 0.75,1.0"}},
        {'W', {1.06, "L 0.03,1.0 0.27,0 0.53,0.8 0.79,0 1.03,1.0"}},
        {'X', {0.78, "L 0.72,1.0 0.06,0 | L 0.06,1.0 0.72,0"}},
        {'Y', {0.78, "L 0.04,1.0 0.39,0.5 0.74,1.0 | L 0.39,0.5 0.39,0"}},
        {'Z', {0.8, "L 0.08,1.0 0.7,1.0 0.08,0 0.72,0"}},
        // figures (height 1)
        {'0', {0.68, "L E0.33,0.5,0.28,0.5,90,450", NAN, NAN, NAN, NAN, false}},
        {'1', {0.5, "L 0.12,0.8 0.34,1.0 0.34,0", NAN, NAN, NAN, NAN, false}},
        {'2', {0.68, "S 0.07,0.78 0.15,0.94 0.33,1.0 0.51,0.94 0.59,0.76 0.53,0.58 0.3,0.3 0.07,0.0 | L 0.07,0 0.63,0", NAN, NAN, NAN, NAN, false}},
        {'3', {0.68, "S 0.07,0.88 0.25,1.0 0.45,0.98 0.57,0.86 0.55,0.68 0.33,0.56 | S 0.33,0.56 0.55,0.46 0.61,0.26 0.53,0.08 0.33,0 0.15,0.02 0.05,0.12", NAN, NAN, NAN, NAN, false}},
        {'4', {0.7, "L 0.47,0 0.47,1.0 0.05,0.3 0.65,0.3", NAN, NAN, NAN, NAN, false}},
        {'5', {0.68, "L 0.59,1.0 0.15,1.0 0.11,0.56 | S 0.11,0.56 0.31,0.62 0.51,0.56 0.61,0.36 0.57,0.14 0.41,0.0 0.21,0.0 0.07,0.1", NAN, NAN, NAN, NAN, false}},
        {'6', {0.68, "S 0.53,0.98 0.35,1.0 0.17,0.88 0.09,0.6 0.08,0.32 | L E0.34,0.31,0.26,0.31,180,540", NAN, NAN, NAN, NAN, false}},
        {'7', {0.66, "L 0.05,1.0 0.61,1.0 0.23,0", NAN, NAN, NAN, NAN, false}},
        {'8', {0.68, "L E0.33,0.76,0.22,0.24,270,630 | L E0.33,0.27,0.27,0.27,90,450", NAN, NAN, NAN, NAN, false}},
        {'9', {0.68, "L E0.33,0.69,0.25,0.31,0,360 | S 0.58,0.69 0.56,0.4 0.47,0.12 0.31,0 0.13,0.04", NAN, NAN, NAN, NAN, false}},
        // signs
        {'.', {0.26, "D 0.12,0.05", NAN, NAN, NAN, NAN, false}},
        {',', {0.26, "L 0.13,0.06 0.08,-0.14", NAN, NAN, NAN, NAN, false}},
        {'-', {0.48, "L 0.07,0.34 0.41,0.34", NAN, NAN, NAN, NAN, false}},
        {'\'', {0.22, "L 0.11,1.0 0.09,0.76", NAN, NAN, NAN, NAN, false}},
        {'!', {0.28, "L 0.13,1.0 0.13,0.3 | D 0.13,0.05", NAN, NAN, NAN, NAN, false}},
        {'?', {0.62, "S 0.07,0.82 0.17,0.96 0.33,1.0 0.5,0.94 0.56,0.78 0.48,0.62 0.31,0.52 0.29,0.32 | D 0.29,0.05", NAN, NAN, NAN, NAN, false}},
        {'&', {0.84, "S 0.78,0.0 0.3,0.56 0.22,0.76 0.3,0.96 0.44,0.98 0.52,0.84 0.46,0.68 0.16,0.48 0.08,0.26 0.16,0.06 0.34,0 0.54,0.08 0.72,0.34", NAN, NAN, NAN, NAN, false}},
    };
    return g;
}

double numberAt(const char*& p)
{
    char* end = nullptr;
    const double v = std::strtod(p, &end);
    p = end;
    return v;
}

void arcPoints(double cx, double cy, double rx, double ry, double a0, double a1, std::vector<ON_2dPoint>& out)
{
    const int n = std::max(2, int(std::ceil(std::abs(a1 - a0) / 6.0)));
    for (int i = 0; i <= n; ++i) {
        const double a = (a0 + (a1 - a0) * i / n) * ON_PI / 180;
        out.emplace_back(cx + rx * std::cos(a), cy + ry * std::sin(a));
    }
}

// Through the points smoothly (Catmull-Rom), sampled.
std::vector<ON_2dPoint> smoothThrough(const std::vector<ON_2dPoint>& p)
{
    if (p.size() < 3) return p;
    std::vector<ON_2dPoint> out;
    const size_t n = p.size();
    for (size_t i = 0; i + 1 < n; ++i) {
        const ON_2dPoint p0 = i > 0 ? p[i - 1] : p[i] + (p[i] - p[i + 1]);
        const ON_2dPoint p1 = p[i], p2 = p[i + 1];
        const ON_2dPoint p3 = i + 2 < n ? p[i + 2] : p2 + (p2 - p1);
        const int k = 10;
        for (int j = 0; j < k; ++j) {
            const double t = double(j) / k, t2 = t * t, t3 = t2 * t;
            const double x = 0.5 * (2 * p1.x + (-p0.x + p2.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 + (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3);
            const double y = 0.5 * (2 * p1.y + (-p0.y + p2.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 + (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3);
            out.emplace_back(x, y);
        }
    }
    out.push_back(p.back());
    return out;
}

// Straight runs cut into short pieces (so a slant or a bend later stays smooth).
std::vector<ON_2dPoint> densify(const std::vector<ON_2dPoint>& p, double step)
{
    std::vector<ON_2dPoint> out;
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        const double L = p[i].DistanceTo(p[i + 1]);
        const int n = std::max(1, int(std::ceil(L / step)));
        for (int j = 0; j < n; ++j) out.push_back(p[i] + (p[i + 1] - p[i]) * (double(j) / n));
    }
    if (!p.empty()) out.push_back(p.back());
    return out;
}

struct Parsed {
    std::vector<std::vector<ON_2dPoint>> strokes;
    std::vector<ON_2dPoint> dots;
};

Parsed parse(const char* spec)
{
    Parsed out;
    std::string all(spec);
    size_t at = 0;
    while (at <= all.size()) {
        size_t bar = all.find('|', at);
        if (bar == std::string::npos) bar = all.size();
        const std::string part = all.substr(at, bar - at);
        at = bar + 1;
        const char* p = part.c_str();
        while (*p == ' ') ++p;
        if (!*p) continue;
        const char kind = *p++;
        std::vector<ON_2dPoint> pts;
        while (*p) {
            while (*p == ' ') ++p;
            if (!*p) break;
            if (*p == 'A' || *p == 'E') {
                const bool ellipse = *p == 'E';
                ++p;
                double v[6] = {0, 0, 0, 0, 0, 0};
                const int nv = ellipse ? 6 : 5;
                for (int k = 0; k < nv; ++k) {
                    v[k] = numberAt(p);
                    if (*p == ',') ++p;
                }
                if (ellipse) arcPoints(v[0], v[1], v[2], v[3], v[4], v[5], pts);
                else arcPoints(v[0], v[1], v[2], v[2], v[3], v[4], pts);
                continue;
            }
            const double x = numberAt(p);
            if (*p == ',') ++p;
            const double y = numberAt(p);
            pts.emplace_back(x, y);
        }
        if (kind == 'D') {
            for (const auto& q : pts) out.dots.push_back(q);
            continue;
        }
        out.strokes.push_back(kind == 'S' ? smoothThrough(pts) : densify(pts, 0.03));
    }
    return out;
}

}  // namespace

const std::vector<std::string>& handNames()
{
    static const std::vector<std::string> n{"Print", "Script"};
    return n;
}
std::optional<Hand> handNamed(const std::string& text)
{
    std::string t;
    for (char c : text) t += char(std::tolower(static_cast<unsigned char>(c)));
    if (t.empty()) return std::nullopt;
    if (std::string("print").rfind(t, 0) == 0) return Hand::Print;
    if (std::string("script").rfind(t, 0) == 0) return Hand::Script;
    return std::nullopt;
}

const std::string& fontCharacters()
{
    static const std::string s = [] {
        std::string out;
        for (const auto& [c, g] : glyphs()) out += c;
        return out + " ";
    }();
    return s;
}

Line layText(const std::string& text, const FontSet& f)
{
    Line out;
    const double h = f.height > 0 ? f.height : 8;
    out.stroke = f.stroke > 0 ? f.stroke : 0.09 * h;
    const double slant = (f.slant >= 0 ? f.slant : (f.hand == Hand::Script ? 12.0 : 0.0)) * ON_PI / 180;
    const double sh = std::tan(slant);
    const double track = f.tracking * h;
    auto place = [&](const ON_2dPoint& q, double x0) { return ON_2dPoint(x0 + h * (q.x + q.y * sh), h * q.y); };
    double x = 0;
    bool havePrev = false;
    ON_2dPoint prevExit;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        if (ch >= 0x80) {
            // A character outside ASCII (UTF-8): not in this font; skip its bytes.
            size_t len = (ch >= 0xF0) ? 4 : (ch >= 0xE0) ? 3 : 2;
            out.missing += text.substr(i, len);
            i += len - 1;
            havePrev = false;
            continue;
        }
        if (ch == ' ') {
            x += 0.36 * h + track;
            havePrev = false;
            continue;
        }
        const auto it = glyphs().find(char(ch));
        if (it == glyphs().end()) {
            out.missing += char(ch);
            havePrev = false;
            continue;
        }
        const Glyph& g = it->second;
        const Parsed p = parse(g.strokes);
        if (p.strokes.empty() && p.dots.empty()) continue;
        // A sign that is only a dot ('.') starts and ends at it.
        const ON_2dPoint first = p.strokes.empty() ? p.dots.front() : p.strokes.front().front();
        const ON_2dPoint last = p.strokes.empty() ? p.dots.back() : p.strokes.back().back();
        const ON_2dPoint entryL = std::isnan(g.entryX) ? first : ON_2dPoint(g.entryX, g.entryY);
        const ON_2dPoint exitL = std::isnan(g.exitX) ? last : ON_2dPoint(g.exitX, g.exitY);
        const bool join = f.hand == Hand::Script && g.joins && havePrev;
        if (join) {
            // The next letter starts far enough right of where the last one left off for a joining stroke.
            const ON_2dPoint e0 = place(entryL, x);
            const double need = prevExit.x + 0.1 * h;
            if (e0.x < need) x += need - e0.x;
        }
        const double x0 = x;
        double lo = 1e300, hi = -1e300;
        for (const auto& s : p.strokes) {
            std::vector<ON_2dPoint> line;
            for (const auto& q : s) {
                line.push_back(place(q, x0));
                lo = std::min(lo, line.back().x), hi = std::max(hi, line.back().x);
            }
            out.strokes.push_back(std::move(line));
        }
        // Dots: an i's and j's (left out when asked), a full stop's always.
        if (f.dots || p.strokes.empty())
            for (const auto& d : p.dots) {
                out.dots.push_back(place(d, x0));
                lo = std::min(lo, out.dots.back().x), hi = std::max(hi, out.dots.back().x);
            }
        if (join) {
            // A joining stroke from the last letter's exit to this one's entry, level at both ends.
            const ON_2dPoint a = prevExit, b = place(entryL, x0);
            const double k = std::max(0.05 * h, 0.4 * std::abs(b.x - a.x));
            const ON_2dPoint c1(a.x + k, a.y), c2(b.x - k, b.y);
            std::vector<ON_2dPoint> con;
            for (int j = 0; j <= 24; ++j) {
                const double t = j / 24.0, u = 1 - t;
                con.push_back(u * u * u * a + 3 * u * u * t * c1 + 3 * u * t * t * c2 + t * t * t * b);
            }
            out.strokes.push_back(std::move(con));
        }
        out.letters.push_back({lo, hi});
        out.letterText += char(ch);
        prevExit = place(exitL, x0);
        havePrev = g.joins;
        x += g.advance * h + track;
    }
    for (const auto& s : out.strokes)
        for (const auto& q : s) out.box.Set(ON_3dPoint(q.x, q.y, 0), out.box.IsValid());
    for (const auto& d : out.dots) out.box.Set(ON_3dPoint(d.x, d.y, 0), out.box.IsValid());
    return out;
}

}  // namespace dn::lettering

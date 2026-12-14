// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65D: materials drawn on a diagram's faces (DiagramMaterials.h). Each drawing is our own: a few families of
// parallel lines (and dots) in the face's coordinates, in metres, world-anchored so neighbouring faces line up.
#include "core/DiagramMaterials.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool hasWord(const std::string& text, const std::vector<std::string>& words)
{
    for (const std::string& w : words)
        if (!w.empty() && text.find(lower(w)) != std::string::npos) return true;
    return false;
}

}  // namespace

DiagramMaterialMatch diagramMaterialOf(const DiagramStyle& style, const std::string& materialName)
{
    DiagramMaterialMatch out;
    if (materialName.empty()) return out;
    const std::string name = lower(materialName);
    // "pattern:<id>" or "pattern:<id>/<variant>": named directly.
    if (name.rfind("pattern:", 0) == 0) {
        std::string id = name.substr(8), variant;
        if (const size_t slash = id.find('/'); slash != std::string::npos) variant = id.substr(slash + 1), id = id.substr(0, slash);
        for (const DiagramPattern& p : style.materials.patterns)
            if (p.id == id) {
                out.pattern = &p;
                out.variant = variant;
            }
        return out;
    }
    for (const DiagramPattern& p : style.materials.patterns) {
        if (!hasWord(name, p.match)) continue;
        out.pattern = &p;
        for (const auto& [variant, words] : p.variants)
            if (hasWord(name, words)) {
                out.variant = variant;
                break;
            }
        return out;
    }
    return out;
}

namespace diagram_detail {

namespace {

// A number in 0..1 for an integer and a salt (the same everywhere: a pattern is the same each time it is drawn).
double h01(long long i, int salt)
{
    std::uint64_t x = std::uint64_t(i) * 0x9E3779B97F4A7C15ull + std::uint64_t(salt) * 0xBF58476D1CE4E5B9ull;
    x ^= x >> 31;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 29;
    return double(x >> 11) / double(1ull << 53);
}

struct Family {
    std::vector<std::array<double, 4>> segs;  // a0, b0, a1, b1 (metres in the face's plane)
    std::vector<std::array<double, 3>> dots;  // a, b, radius (drawing units)
    double gap = 1e9;                         // its lines this far apart on the drawing (drawing units)
    double opacity = 1;
    double width = 1;                         // times the hatch line's
};

struct Ctx {
    double a0, a1, b0, b1;  // metres
    double gA, gB;          // drawing units a metre: between lines of constant a / of constant b
    double minGap;
    int skip;
    size_t budget;          // segments this face may still have
};

// Every k-th line of a spacing d, so that they are at least minGap apart; 0 when even every skip-th is too close.
int stepFor(double d, double perMetre, const Ctx& c, int skip)
{
    const double g = d * perMetre;
    if (g <= 1e-12) return 0;
    const int k = std::max(1, int(std::ceil(c.minGap / g - 1e-9)));
    return k <= skip ? k : 0;
}


// Lines of constant b (level, along u) at n d for every k-th n, across the face.
void levelLines(Family& f, const Ctx& c, double d, int k, double offset = 0)
{
    const long long n0 = (long long)std::ceil((c.b0 - offset) / d), n1 = (long long)std::floor((c.b1 - offset) / d);
    for (long long n = n0; n <= n1 && f.segs.size() < c.budget; ++n)
        if ((n % k + k) % k == 0) f.segs.push_back({c.a0, offset + n * d, c.a1, offset + n * d});
    f.gap = k * d * c.gB;
}

// Lines of constant a (upright, along v).
void uprightLines(Family& f, const Ctx& c, double d, int k, double offset = 0)
{
    const long long n0 = (long long)std::ceil((c.a0 - offset) / d), n1 = (long long)std::floor((c.a1 - offset) / d);
    for (long long n = n0; n <= n1 && f.segs.size() < c.budget; ++n)
        if ((n % k + k) % k == 0) f.segs.push_back({offset + n * d, c.b0, offset + n * d, c.b1});
    f.gap = k * d * c.gA;
}

// Brick: level bed joints a course apart and the head joints of the bond. Too far to see every course, the bond is drawn
// enlarged (every k-th course, the joints k bricks apart, the same stagger), as a small drawing shows brick: the bond still
// reads, the ink stays light. Wapan (reclaimed bricks and tiles laid together): courses of many heights and short pieces
// of many lengths, enlarged the same way.
std::vector<Family> brick(const DiagramPattern& p, const std::string& variant, const Ctx& c)
{
    std::vector<Family> out;
    const double course0 = p.size("course", 0.075), len0 = p.size("length", 0.225), head0 = p.size("header", 0.1125);
    if (variant == "wapan") {
        const double avg = 0.095;  // the average row
        const int k = stepFor(avg, c.gB, c, c.skip);
        if (!k) return out;
        const double band = 0.6 * k;
        std::vector<std::pair<double, double>> rows;
        for (long long j = (long long)std::floor(c.b0 / band); j * band <= c.b1; ++j) {
            double t = 0;
            for (int m = 0; t < band - 1e-9 && m < 40; ++m) {
                double h = k * (0.04 + 0.11 * h01(j * 64 + m, 11));
                if (t + h > band - 0.03 * k) h = band - t;
                rows.push_back({j * band + t, j * band + t + h});
                t += h;
            }
        }
        Family bed, heads;
        for (const auto& r : rows)
            if (r.first >= c.b0 && r.first <= c.b1 && bed.segs.size() < c.budget) bed.segs.push_back({c.a0, r.first, c.a1, r.first});
        bed.gap = std::max(c.minGap, k * avg * c.gB);
        out.push_back(std::move(bed));
        heads.opacity = 0.7;
        for (size_t r = 0; r < rows.size() && heads.segs.size() < c.budget; ++r) {
            const long long id = (long long)std::llround(rows[r].first / k * 1000);
            const double lo = std::max(c.b0, rows[r].first), hi = std::min(c.b1, rows[r].second);
            if (hi <= lo) continue;
            double a = std::floor(c.a0 / k) * k - 0.4 * k * h01(id, 12);
            for (int m = 0; a <= c.a1 && m < 4000; ++m) {
                if (a >= c.a0) heads.segs.push_back({a, lo, a, hi});
                a += k * (0.1 + 0.3 * h01(id * 131 + m, 13));
            }
        }
        heads.gap = std::max(c.minGap, 0.25 * k * c.gA);
        out.push_back(std::move(heads));
        return out;
    }
    const int k = stepFor(course0, c.gB, c, c.skip);
    if (!k) return out;
    const double course = k * course0, len = k * len0, head = k * head0;
    Family bed;
    levelLines(bed, c, course, 1);
    out.push_back(std::move(bed));
    const double closest = variant == "english" || variant == "flemish" ? head : len;
    if (closest * c.gA < c.minGap * 1.2) return out;
    Family heads;
    heads.opacity = k == 1 ? 0.85 : 0.65;
    const long long r0 = (long long)std::floor(c.b0 / course), r1 = (long long)std::ceil(c.b1 / course);
    for (long long r = r0; r < r1 && heads.segs.size() < c.budget; ++r) {
        const bool odd = (r % 2 + 2) % 2 == 1;
        const double lo = std::max(c.b0, r * course), hi = std::min(c.b1, (r + 1) * course);
        auto joints = [&](double unit, double offset, double second) {
            for (long long m = (long long)std::floor((c.a0 - offset) / unit) - 1; offset + m * unit <= c.a1 && heads.segs.size() < c.budget; ++m) {
                const double a = offset + m * unit;
                if (a >= c.a0) heads.segs.push_back({a, lo, a, hi});
                if (second > 0 && a + second >= c.a0 && a + second <= c.a1) heads.segs.push_back({a + second, lo, a + second, hi});
            }
        };
        if (variant == "stack") joints(len, 0, 0);
        else if (variant == "english") odd ? joints(head, head / 2, 0) : joints(len, 0, 0);
        else if (variant == "flemish") joints(len + head, odd ? (len + head) / 2 : 0, len);
        else joints(len, odd ? len / 2 : 0, 0);  // stretcher (running) bond
    }
    heads.gap = closest * c.gA;
    out.push_back(std::move(heads));
    return out;
}

// Stone: courses of uneven height with staggered upright joints (ashlar), or thin layers of many heights with a few long
// joints (layered); enlarged as brick is when too far to see each course.
std::vector<Family> stone(const DiagramPattern& p, const std::string& variant, const Ctx& c)
{
    std::vector<Family> out;
    const bool layered = variant == "layered";
    const double course0 = p.size(layered ? "layer" : "course", layered ? 0.07 : 0.45);
    const double jitter = layered ? 0.35 : 0.2;
    const int k = stepFor(course0 * (1 - jitter), c.gB, c, c.skip);
    if (!k) return out;
    const double course = k * course0;
    std::vector<double> bounds;
    for (long long n = (long long)std::floor(c.b0 / course) - 1; n * course <= c.b1 + course; ++n) {
        const double b = n * course + (h01(n, 21) - 0.5) * 2 * jitter * course;
        if (b >= c.b0 && b <= c.b1) bounds.push_back(b);
    }
    std::sort(bounds.begin(), bounds.end());
    Family beds;
    for (double b : bounds)
        if (beds.segs.size() < c.budget) beds.segs.push_back({c.a0, b, c.a1, b});
    beds.gap = std::max(c.minGap, course * c.gB);
    out.push_back(std::move(beds));
    const double lmin = k * p.size(layered ? "piece_min" : "length_min", layered ? 0.8 : 0.6);
    const double lmax = k * p.size(layered ? "piece_max" : "length_max", layered ? 2.2 : 1.3);
    if (lmin * c.gA < c.minGap * 1.5) return out;
    Family ups;
    ups.opacity = k == 1 ? 0.85 : 0.65;
    for (size_t r = 0; r + 1 < bounds.size() && ups.segs.size() < c.budget; ++r) {
        const long long id = (long long)std::llround(bounds[r] / k * 1000);
        double a = std::floor(c.a0 / lmax) * lmax - lmax * h01(id, 22);
        for (int m = 0; a <= c.a1 && m < 4000; ++m) {
            if (a >= c.a0 && (!layered || h01(id * 7 + m, 24) < 0.35)) ups.segs.push_back({a, bounds[r], a, bounds[r + 1]});
            a += lmin + (lmax - lmin) * h01(id * 131 + m, 23);
        }
    }
    ups.gap = lmin * c.gA;
    out.push_back(std::move(ups));
    return out;
}

// Timber battens (slats with gaps: both edges of each when wide enough to see, else one heavier line each) and boards
// (one light line at each joint). Upright unless the name says level (weatherboards).
std::vector<Family> timber(const DiagramPattern& p, const std::string& variant, const Ctx& c, bool battens)
{
    std::vector<Family> out;
    const bool level = variant == "level";
    const double spacing = p.size("spacing", battens ? 0.12 : 0.15), width = p.size("width", 0.045);
    const double g = level ? c.gB : c.gA;
    const int k = stepFor(spacing, g, c, c.skip);
    if (!k) return out;
    Family f;
    if (level) levelLines(f, c, spacing, k);
    else uprightLines(f, c, spacing, k);
    f.opacity = battens ? 1.15 : 0.8;
    out.push_back(f);
    if (battens && k == 1 && width * g >= 0.9) {
        Family edge;
        if (level) levelLines(edge, c, spacing, 1, width);
        else uprightLines(edge, c, spacing, 1, width);
        edge.opacity = 1.0;
        edge.gap = width * g;  // the pair reads as one slat: kept light by the cover over the slat's spacing below
        edge.gap = std::max(edge.gap, spacing * g * 0.5);
        out.push_back(std::move(edge));
    }
    return out;
}

// Fair-faced concrete: the formwork's panel joints (1.8 x 0.9 m by default) and, near enough, the tie holes in each
// panel; board-marked concrete: the boards' level lines and the pours' joints.
std::vector<Family> concrete(const DiagramPattern& p, const std::string& variant, const Ctx& c)
{
    std::vector<Family> out;
    if (variant == "board") {
        const double board = p.size("board", 0.1), pour = p.size("pour", 2.4);
        if (const int k = stepFor(board, c.gB, c, std::max(c.skip, 8))) {
            Family f;
            levelLines(f, c, board, k);
            f.opacity = 0.7;
            out.push_back(std::move(f));
        }
        if (const int k = stepFor(pour, c.gA, c, 2)) {
            Family f;
            uprightLines(f, c, pour, k);
            out.push_back(std::move(f));
        }
        return out;
    }
    const double w = p.size("panel_width", 1.8), h = p.size("panel_height", 0.9);
    const int kh = stepFor(h, c.gB, c, c.skip), kw = stepFor(w, c.gA, c, c.skip);
    if (!kh && !kw) return out;
    if (kh) {
        Family f;
        levelLines(f, c, h, kh);
        out.push_back(std::move(f));
    }
    if (kw) {
        Family f;
        uprightLines(f, c, w, kw);
        out.push_back(std::move(f));
    }
    // Tie holes: three across, two up each panel.
    const int across = int(std::lround(p.size("ties_across", 3))), up = int(std::lround(p.size("ties_up", 2)));
    const double ta = w / std::max(1, across), tb = h / std::max(1, up);
    if (kh == 1 && kw == 1 && ta * c.gA >= c.minGap * 0.9 && tb * c.gB >= c.minGap * 0.9) {
        Family ties;
        const double r = std::clamp(0.016 * std::min(c.gA, c.gB), 0.32, 1.4);
        for (long long i = (long long)std::floor(c.a0 / ta); (i + 0.5) * ta <= c.a1 && ties.dots.size() < c.budget; ++i)
            for (long long j = (long long)std::floor(c.b0 / tb); (j + 0.5) * tb <= c.b1 && ties.dots.size() < c.budget; ++j) {
                const double a = (i + 0.5) * ta, b = (j + 0.5) * tb;
                if (a >= c.a0 && b >= c.b0) ties.dots.push_back({a, b, r});
            }
        ties.opacity = 1.4;
        out.push_back(std::move(ties));
    }
    return out;
}

// Roof tiles: the rows running down the slope, and fainter courses across it.
std::vector<Family> tile(const DiagramPattern& p, const Ctx& c)
{
    std::vector<Family> out;
    const double row = p.size("row", 0.2), course = p.size("course", 0.25);
    if (const int k = stepFor(row, c.gA, c, c.skip)) {
        Family f;
        uprightLines(f, c, row, k);
        out.push_back(std::move(f));
    } else {
        return out;
    }
    if (const int k = stepFor(course, c.gB, c, c.skip)) {
        Family f;
        levelLines(f, c, course, k);
        f.opacity = 0.55;
        out.push_back(std::move(f));
    }
    return out;
}

// Metal panels: a standing seam every panel width (a double line near enough), no courses.
std::vector<Family> seam(const DiagramPattern& p, const Ctx& c)
{
    std::vector<Family> out;
    const double pitch = p.size("spacing", 0.5), width = p.size("seam", 0.04);
    const int k = stepFor(pitch, c.gA, c, c.skip);
    if (!k) return out;
    Family f;
    uprightLines(f, c, pitch, k);
    f.opacity = 1.1;
    out.push_back(f);
    if (k == 1 && width * c.gA >= 0.8) {
        Family e;
        uprightLines(e, c, pitch, 1, width);
        e.gap = pitch * c.gA;
        out.push_back(std::move(e));
    }
    return out;
}

// Glass: two short strokes of a reflection across each pane (a long pane: a pair every two and a half heights).
std::vector<Family> glass(const DiagramPattern& p, const Ctx& c)
{
    std::vector<Family> out;
    const double W = c.a1 - c.a0, H = c.b1 - c.b0;
    if (std::min(W * c.gA, H * c.gB) < p.size("min_px", 7)) return out;
    const int groups = std::max(1, int(std::lround(W / (2.5 * std::max(H, 1e-9)))));
    Family f;
    const double w = W / groups, m = std::min(w, H);
    for (int i = 0; i < groups; ++i) {
        const double x0 = c.a0 + i * w;
        const double sa = x0 + 0.28 * w, sb = c.b0 + 0.3 * H;
        f.segs.push_back({sa, sb, sa + 0.42 * m, sb + 0.42 * m});
        f.segs.push_back({sa + 0.17 * m, sb, sa + 0.17 * m + 0.24 * m, sb + 0.24 * m});
    }
    f.gap = 1e9;
    f.opacity = 1.2;
    out.push_back(std::move(f));
    return out;
}

// Card 66C: a jewelry finish (sizes in millimetres; the face's metres times 1000). Hammered: a field of shallow round
// facets, each drawn as the short shadowed arc on its far side; brushed: fine parallel lines broken into long dashes;
// matte and sandblast: an even stipple; oxidised: close diagonal lines (the metal dark); polished: two reflection
// strokes, as glass. Too small to see (a facet under the gap), nothing.
std::vector<Family> finish(const DiagramPattern& p, const std::string& variant, const Ctx& c)
{
    std::vector<Family> out;
    const double mm = 0.001;
    const double W = c.a1 - c.a0, H = c.b1 - c.b0;
    if (variant == "polished" || variant.empty()) return glass(p, c);
    if (variant == "hammered") {
        const double f = p.size("facet_mm", 1.6) * mm;
        if (f * std::min(c.gA, c.gB) < 1.6 * c.minGap) return out;
        Family arcs;
        const double r = 0.42 * f;
        for (long long j = (long long)std::floor(c.b0 / (0.87 * f)) - 1; j * 0.87 * f <= c.b1 + f && arcs.segs.size() < c.budget; ++j)
            for (long long i = (long long)std::floor(c.a0 / f) - 1; i * f <= c.a1 + f && arcs.segs.size() < c.budget; ++i) {
                const double ca = (i + 0.5 * double(j & 1) + 0.3 * (h01(i * 131 + j, 21) - 0.5)) * f;
                const double cb = (j + 0.3 * (h01(j * 173 + i, 22) - 0.5)) * 0.87 * f;
                const double rr = r * (0.8 + 0.4 * h01(i * 7 + j * 11, 23));
                // The arc on the side away from the light (lower right), four strokes.
                const double s0 = -1.9 + 0.4 * (h01(i + j * 57, 24) - 0.5);
                for (int k = 0; k < 4; ++k) {
                    const double t0 = s0 + 0.42 * k, t1 = t0 + 0.42;
                    arcs.segs.push_back({ca + rr * std::cos(t0), cb + rr * std::sin(t0), ca + rr * std::cos(t1), cb + rr * std::sin(t1)});
                }
            }
        arcs.gap = 0.5 * f * std::min(c.gA, c.gB);
        arcs.opacity = 1.3;
        out.push_back(std::move(arcs));
        return out;
    }
    if (variant == "brushed") {
        const double pitch = p.size("pitch_mm", 0.25) * mm;
        const int k = stepFor(pitch, c.gB, c, c.skip);
        if (!k) return out;
        Family f;
        const double d = pitch * k;
        for (long long n = (long long)std::ceil(c.b0 / d); n * d <= c.b1 && f.segs.size() < c.budget; ++n) {
            // Long dashes of random length along the line, small gaps between them.
            double a = c.a0 - h01(n, 31) * 0.3 * W;
            for (int q = 0; a < c.a1 && q < 64; ++q) {
                const double len = (0.15 + 0.45 * h01(n * 64 + q, 32)) * W, gap = (0.03 + 0.08 * h01(n * 64 + q, 33)) * W;
                f.segs.push_back({std::max(a, c.a0), n * d, std::min(a + len, c.a1), n * d});
                a += len + gap;
            }
        }
        f.gap = d * c.gB;
        f.opacity = 0.8;
        out.push_back(std::move(f));
        return out;
    }
    if (variant == "matte" || variant == "sandblast") {
        const bool matte = variant == "matte";
        const double g = p.size(matte ? "matte_mm" : "grain_mm", matte ? 0.5 : 0.3) * mm;
        const double cell = std::max(g, c.minGap * 0.9 / std::max(std::min(c.gA, c.gB), 1e-12));
        Family dots;
        const double rad = std::clamp(0.12 * c.minGap, 0.35, 0.6);
        for (long long j = (long long)std::floor(c.b0 / cell); j * cell <= c.b1 && dots.dots.size() < c.budget; ++j)
            for (long long i = (long long)std::floor(c.a0 / cell); i * cell <= c.a1 && dots.dots.size() < c.budget; ++i) {
                if (h01(i * 9176 + j, 41) > (matte ? 0.35 : 0.6)) continue;
                dots.dots.push_back({(i + h01(i * 31 + j, 42)) * cell, (j + h01(j * 37 + i, 43)) * cell, rad});
            }
        dots.opacity = matte ? 1.0 : 1.3;
        out.push_back(std::move(dots));
        return out;
    }
    if (variant == "oxidised") {
        const double pitch = p.size("hatch_mm", 0.6) * mm;
        const int k = stepFor(pitch, std::min(c.gA, c.gB), c, c.skip);
        if (!k) return out;
        Family f;
        const double d = pitch * k * 1.4142;
        for (double t = c.a0 - H; t <= c.a1 && f.segs.size() < c.budget; t += d) f.segs.push_back({t, c.b0, t + H, c.b1});
        f.gap = pitch * k * std::min(c.gA, c.gB);
        f.opacity = 1.2;
        out.push_back(std::move(f));
        return out;
    }
    return out;
}

// --- clipping a segment to the face's rings (even-odd), on the drawing

bool insideEvenOdd(const std::vector<std::vector<ON_2dPoint>>& rings, const ON_2dPoint& p)
{
    bool in = false;
    for (const auto& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            if (((r[i].y > p.y) != (r[j].y > p.y)) && p.x < (r[j].x - r[i].x) * (p.y - r[i].y) / (r[j].y - r[i].y) + r[i].x) in = !in;
    return in;
}

void clipSegment(const std::vector<std::vector<ON_2dPoint>>& rings, const ON_2dPoint& p, const ON_2dPoint& q, std::vector<std::vector<ON_2dPoint>>& out)
{
    std::vector<double> ts = {0, 1};
    const ON_2dVector d = q - p;
    for (const auto& r : rings)
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
            const ON_2dPoint &a = r[j], &b = r[i];
            const ON_2dVector e = b - a;
            const double den = d.x * e.y - d.y * e.x;
            if (std::fabs(den) < 1e-300) continue;
            const ON_2dVector w = a - p;
            const double t = (w.x * e.y - w.y * e.x) / den, u = (w.x * d.y - w.y * d.x) / den;
            if (t > 0 && t < 1 && u >= 0 && u <= 1) ts.push_back(t);
        }
    std::sort(ts.begin(), ts.end());
    for (size_t i = 0; i + 1 < ts.size(); ++i) {
        if (ts[i + 1] - ts[i] < 1e-9) continue;
        const double tm = 0.5 * (ts[i] + ts[i + 1]);
        if (!insideEvenOdd(rings, p + d * tm)) continue;
        // Joined to the piece before when they meet (a line across a seam of the triangulation stays one).
        const ON_2dPoint s0 = p + d * ts[i], s1 = p + d * ts[i + 1];
        if (!out.empty() && out.back().size() == 2 && (out.back()[1] - s0).Length() < 1e-12) out.back()[1] = s1;
        else out.push_back({s0, s1});
    }
}

double ringsArea(const std::vector<std::vector<ON_2dPoint>>& rings)
{
    double a = 0;
    for (const auto& r : rings) {
        double s = 0;
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) s += (r[j].x + r[i].x) * (r[j].y - r[i].y);
        a += s / 2;
    }
    return std::fabs(a);
}

}  // namespace

int patternCode(const DiagramMaterialMatch& m, int* variant)
{
    int v = 0, code = 0;
    if (m.pattern) {
        const std::string& d = m.pattern->draw;
        code = d == "brick" ? 1 : d == "stone" ? 2 : d == "battens" ? 3 : d == "boards" ? 4 : d == "concrete" ? 5 : d == "tile" ? 6 : d == "seam" ? 7 : d == "glass" ? 8 : d == "finish" ? 9 : 0;
        if (code == 1) v = m.variant == "flemish" ? 1 : m.variant == "english" ? 2 : m.variant == "stack" ? 3 : m.variant == "wapan" ? 4 : 0;
        if (code == 2) v = m.variant == "layered" ? 1 : 0;
        if (code == 3 || code == 4) v = m.variant == "level" ? 1 : 0;
        if (code == 5) v = m.variant == "board" ? 1 : 0;
        // Card 66C: a jewelry finish.
        if (code == 9)
            v = m.variant == "matte" ? 1 : m.variant == "hammered" ? 2 : m.variant == "brushed" ? 3 : m.variant == "sandblast" ? 4 : m.variant == "oxidised" ? 5 : 0;
    }
    if (variant) *variant = v;
    return code;
}

std::vector<DiagramItem> hatchItems(const HatchRaw& h, const DiagramStyle& st, double s, double far, size_t& segments)
{
    std::vector<DiagramItem> items;
    const DiagramMaterials& mt = st.materials;
    const size_t tileLimit = 60000;
    if (!h.pattern || h.rings.empty() || segments >= tileLimit || s <= 0) return items;
    if (ringsArea(h.rings) * s * s < mt.minFace) return items;
    // Drawing units a metre between lines of constant a (upright ones) and of constant b (level ones).
    const double cross = std::fabs(h.pu.x * h.pv.y - h.pu.y * h.pv.x);
    const double lu = h.pu.Length(), lv = h.pv.Length();
    if (cross < 1e-12 || lu < 1e-12 || lv < 1e-12) return items;  // seen edge-on
    Ctx c;
    c.a0 = h.a0 / h.metre, c.a1 = h.a1 / h.metre, c.b0 = h.b0 / h.metre, c.b1 = h.b1 / h.metre;
    c.gA = s * h.metre * cross / lv;
    c.gB = s * h.metre * cross / lu;
    c.minGap = mt.minGap;
    c.skip = std::max(1, h.pattern->skip);
    c.budget = std::min<size_t>(6000, tileLimit - segments);
    const std::string& d = h.pattern->draw;
    // Tiles and seams on roofs (sloped or level faces), the walls' materials on upright faces (not on a wall's top or a
    // block's roof); glass wherever it is.
    if ((d == "tile" || d == "seam") && h.nz < 0.15) return items;
    if (d != "tile" && d != "seam" && d != "glass" && d != "finish" && std::fabs(h.nz) > 0.7) return items;  // 66C: finishes everywhere
    std::vector<Family> fams = d == "brick"      ? brick(*h.pattern, h.variant, c)
                               : d == "stone"    ? stone(*h.pattern, h.variant, c)
                               : d == "battens"  ? timber(*h.pattern, h.variant, c, true)
                               : d == "boards"   ? timber(*h.pattern, h.variant, c, false)
                               : d == "concrete" ? concrete(*h.pattern, h.variant, c)
                               : d == "tile"     ? tile(*h.pattern, c)
                               : d == "seam"     ? seam(*h.pattern, c)
                               : d == "glass"    ? glass(*h.pattern, c)
                               : d == "finish"   ? finish(*h.pattern, h.variant, c)
                                                 : std::vector<Family>{};
    auto at = [&](double a, double b) { return h.q0 + h.pu * (a * h.metre) + h.pv * (b * h.metre); };
    const double base = mt.line.opacity * h.pattern->opacity * (1 - mt.farFade * far);
    for (const Family& f : fams) {
        const double width = mt.line.width * f.width;
        // Light: never more ink on the face than the style's cover, however close the lines are.
        double opacity = std::min(base * f.opacity, mt.cover * f.gap / std::max(width * st.drawScale, 1e-9));
        opacity = std::clamp(opacity, 0.0, 1.0);
        if (opacity < 0.04) continue;
        if (!f.segs.empty()) {
            DiagramItem it;
            it.kind = DiagramItem::Kind::Polyline;
            it.layer = "material";
            it.role = "material";
            it.source = h.source;
            it.stroke = true;
            it.strokeColor = mt.line.color;
            it.strokeOpacity = opacity;
            it.width = width;
            it.round = mt.line.round;
            for (const auto& sg : f.segs) clipSegment(h.rings, at(sg[0], sg[1]), at(sg[2], sg[3]), it.rings);
            segments += it.rings.size();
            if (!it.rings.empty()) items.push_back(std::move(it));
        }
        if (!f.dots.empty()) {
            DiagramItem it;
            it.kind = DiagramItem::Kind::Polygon;
            it.layer = "material";
            it.role = "material";
            it.source = h.source;
            it.fill = true;
            it.fillColor = mt.line.color;
            it.fillOpacity = std::clamp(base * f.opacity, 0.0, 1.0);
            for (const auto& dt : f.dots) {
                const ON_2dPoint centre = at(dt[0], dt[1]);
                if (!insideEvenOdd(h.rings, centre)) continue;
                const double r = dt[2] / s;  // drawing units to model units (placing scales by s)
                std::vector<ON_2dPoint> ring;
                for (int k = 0; k < 8; ++k) ring.push_back(centre + ON_2dVector(r * std::cos(k * ON_PI / 4), r * std::sin(k * ON_PI / 4)));
                it.rings.push_back(std::move(ring));
            }
            segments += it.rings.size();
            if (!it.rings.empty()) items.push_back(std::move(it));
        }
    }
    return items;
}

}  // namespace diagram_detail

}  // namespace dn

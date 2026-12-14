// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39B1 (docs/commands/batch39_plan.md): measuring on a reference image (see ImageMeasure.h).
#include "core/ImageMeasure.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

double colourDistance(std::uint32_t a, std::uint32_t b)
{
    const double dr = double((a >> 16) & 0xff) - double((b >> 16) & 0xff);
    const double dg = double((a >> 8) & 0xff) - double((b >> 8) & 0xff);
    const double db = double(a & 0xff) - double(b & 0xff);
    return std::sqrt(dr * dr + dg * dg + db * db);
}

double tanDeg(double d) { return std::tan(d * kPi / 180); }

}  // namespace

ImageFit ImageFit::of(double iw, double ih, double vw, double vh)
{
    ImageFit f;
    if (!(iw > 0) || !(ih > 0) || !(vw > 0) || !(vh > 0)) return f;
    f.scale = std::min(vw / iw, vh / ih);
    f.x0 = (vw - iw * f.scale) / 2;
    f.y0 = (vh - ih * f.scale) / 2;
    return f;
}

ImageBackground imageBackground(const RgbImage& img)
{
    ImageBackground bg;
    if (img.empty()) return bg;
    // The border's colours in steps of 16; the most common step, then the mean of the pixels in it.
    std::map<std::uint32_t, std::pair<int, std::array<double, 3>>> count;
    int total = 0;
    auto add = [&](int x, int y) {
        const std::uint32_t c = img.at(x, y);
        const std::uint32_t key = ((c >> 20) & 0xf) << 8 | ((c >> 12) & 0xf) << 4 | ((c >> 4) & 0xf);
        auto& e = count[key];
        ++e.first;
        e.second[0] += (c >> 16) & 0xff, e.second[1] += (c >> 8) & 0xff, e.second[2] += c & 0xff;
        ++total;
    };
    const int step = std::max(1, std::max(img.width, img.height) / 400);
    for (int x = 0; x < img.width; x += step) add(x, 0), add(x, img.height - 1);
    for (int y = 0; y < img.height; y += step) add(0, y), add(img.width - 1, y);
    auto best = count.begin();
    for (auto it = count.begin(); it != count.end(); ++it)
        if (it->second.first > best->second.first) best = it;
    const int n = std::max(1, best->second.first);
    const auto r = std::uint32_t(std::lround(best->second.second[0] / n)), g = std::uint32_t(std::lround(best->second.second[1] / n)),
               b = std::uint32_t(std::lround(best->second.second[2] / n));
    bg.colour = r << 16 | g << 8 | b;
    bg.share = total ? double(best->second.first) / total : 0;
    // The border's own spread (a soft gradient) widens the tolerance a little.
    double spread = 0;
    for (int x = 0; x < img.width; x += step) {
        for (int y : {0, img.height - 1}) {
            const double d = colourDistance(img.at(x, y), bg.colour);
            if (d < 60) spread = std::max(spread, d);
        }
    }
    bg.tolerance = std::clamp(28.0 + spread, 30.0, 70.0);
    return bg;
}

bool isForeground(const RgbImage& img, const ImageBackground& bg, int x, int y)
{
    if (x < 0 || y < 0 || x >= img.width || y >= img.height) return false;
    return colourDistance(img.at(x, y), bg.colour) > bg.tolerance;
}

std::vector<Span> mergeSpans(std::vector<Span> spans, double join)
{
    std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.from < b.from; });
    std::vector<Span> out;
    for (const Span& s : spans) {
        if (!out.empty() && s.from <= out.back().to + join) out.back().to = std::max(out.back().to, s.to);
        else out.push_back(s);
    }
    return out;
}

std::vector<Span> foregroundSpans(const RgbImage& img, const ImageBackground& bg, const ON_2dPoint& a, const ON_2dPoint& b,
                                  const std::optional<PixelBox>& clip, double minRun, const std::vector<unsigned char>* only)
{
    std::vector<Span> runs;
    if (img.empty()) return runs;
    const double len = a.DistanceTo(b);
    if (!(len > 0)) return runs;
    const double step = 0.5;
    const int n = int(std::ceil(len / step));
    bool in = false;
    double start = 0;
    for (int i = 0; i <= n + 1; ++i) {
        const double t = std::min(len, i * step);
        const double x = a.x + (b.x - a.x) * t / len, y = a.y + (b.y - a.y) * t / len;
        const bool fg = i <= n && (!clip || clip->contains(x, y)) && isForeground(img, bg, int(std::floor(x)), int(std::floor(y))) &&
                        (!only || (*only)[size_t(int(std::floor(y))) * size_t(img.width) + size_t(int(std::floor(x)))]);
        if (fg && !in) in = true, start = t;
        if (!fg && in) {
            in = false;
            if (t - start >= minRun) runs.push_back({start, t});
        }
    }
    return runs;
}

std::optional<ImagePiece> largestPiece(const RgbImage& img, const ImageBackground& bg, const std::optional<PixelBox>& clip, int minCount)
{
    if (img.empty()) return std::nullopt;
    int x0 = 0, y0 = 0, x1 = img.width - 1, y1 = img.height - 1;
    if (clip) {
        x0 = std::clamp(int(std::floor(clip->left)), 0, img.width - 1), x1 = std::clamp(int(std::ceil(clip->right)), 0, img.width - 1);
        y0 = std::clamp(int(std::floor(clip->top)), 0, img.height - 1), y1 = std::clamp(int(std::ceil(clip->bottom)), 0, img.height - 1);
    }
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0) return std::nullopt;
    std::vector<unsigned char> fg(size_t(w) * size_t(h), 0), grown(fg.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) fg[size_t(y) * size_t(w) + size_t(x)] = isForeground(img, bg, x0 + x, y0 + y) ? 1 : 0;
    // Grown by a pixel (an outline with gaps stays one piece), then the pieces: the one with the most pixels is the
    // object (a label, an axis icon or a speck apart from it left out).
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (fg[size_t(y) * size_t(w) + size_t(x)])
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int X = x + dx, Y = y + dy;
                        if (X >= 0 && Y >= 0 && X < w && Y < h) grown[size_t(Y) * size_t(w) + size_t(X)] = 1;
                    }
    std::vector<int> label(fg.size(), -1);
    int bestCount = 0, bestLabel = -1;
    PixelBox best;
    std::vector<int> stack;
    for (size_t start = 0; start < grown.size(); ++start) {
        if (!grown[start] || label[start] >= 0) continue;
        int count = 0, l = w, r = -1, t = h, bt = -1;
        stack.assign(1, int(start));
        label[start] = int(start);
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            const int x = i % w, y = i / w;
            if (fg[size_t(i)]) {
                ++count;
                l = std::min(l, x), r = std::max(r, x), t = std::min(t, y), bt = std::max(bt, y);
            }
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int X = x + dx, Y = y + dy;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    const size_t j = size_t(Y) * size_t(w) + size_t(X);
                    if (grown[j] && label[j] < 0) label[j] = int(start), stack.push_back(int(j));
                }
        }
        if (count > bestCount && count >= minCount)
            bestCount = count, bestLabel = int(start), best = PixelBox{double(x0 + l), double(y0 + t), double(x0 + r + 1), double(y0 + bt + 1)};
    }
    if (!bestCount) return std::nullopt;
    ImagePiece piece;
    piece.box = best;
    piece.pixels = bestCount;
    piece.mask.assign(img.pixels.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            if (fg[i] && label[i] == bestLabel) piece.mask[size_t(y0 + y) * size_t(img.width) + size_t(x0 + x)] = 1;
        }
    return piece;
}

std::optional<PixelBox> foregroundBox(const RgbImage& img, const ImageBackground& bg, const std::optional<PixelBox>& clip, int minCount)
{
    const auto piece = largestPiece(img, bg, clip, minCount);
    if (!piece) return std::nullopt;
    return piece->box;
}

std::optional<double> unitsPerPixel(const ON_2dPoint& a, const ON_2dPoint& b, double knownLength)
{
    const double px = a.DistanceTo(b);
    if (!(px > 0) || !(knownLength > 0)) return std::nullopt;
    return knownLength / px;
}

// ---- Hidden sizes

const std::vector<std::pair<std::string, std::string>>& hiddenSizeNames()
{
    static const std::vector<std::pair<std::string, std::string>> names = {
        {"wall_height", "a building's wall to the eaves (under a roof)"},
        {"ridge_height", "a pitched roof's ridge above the ground"},
        {"roof_pitch", "a pitched roof's slope, degrees"},
        {"overhang", "how far the eaves stick out past the wall"},
        {"storey_height", "floor to floor"},
        {"depth", "the side the image does not show (front to back)"},
        {"wall_thickness", "an outer wall"},
        {"slab_thickness", "a floor slab or flat roof"},
        {"parapet_height", "a flat roof's low wall"},
        {"door_height", "a door"},
        {"door_width", "a door"},
        {"window_sill", "a window's sill above the floor"},
        {"stair_riser", "one step's rise"},
        {"stair_tread", "one step's going"},
        {"table_height", "a table's top"},
        {"seat_height", "a chair's or stool's seat"},
    };
    return names;
}

std::vector<HiddenSize> guessHiddenSizes(const std::vector<std::string>& asked, const std::map<std::string, double>& known)
{
    auto has = [&](const char* k) { return known.count(k) && known.at(k) > 0; };
    auto get = [&](const char* k) { return known.at(k); };
    const double storeyH = has("storey_height") ? get("storey_height") : 3000;
    const bool storeyKnown = has("storey_height");
    std::vector<HiddenSize> out;
    for (const std::string& name : asked) {
        HiddenSize h;
        h.name = name;
        auto plain = [&](double v, double lo, double hi, const std::string& how, const std::string& check) {
            h.value = v, h.low = lo, h.high = hi, h.how = how, h.check = check;
        };
        if (has(name.c_str())) {
            plain(get(name.c_str()), get(name.c_str()), get(name.c_str()), "given", "");
            h.guess = false;
            h.angle = name == "roof_pitch";
        } else if (name == "roof_pitch") {
            h.angle = true;
            const std::string check = "the gable end seen square (a Front or Right view), or the rise and half the span measured with "
                                      "reference_image op=measure on the gable's plane";
            if (has("ridge_height") && has("wall_height") && has("span")) {
                const double v = std::atan2(get("ridge_height") - get("wall_height"), get("span") / 2) * 180 / kPi;
                plain(v, v, v, "worked out: atan((ridge_height - wall_height) / (span / 2))", "");
                h.guess = false;
            } else if (has("ridge_height") && has("span")) {
                const double rise = get("ridge_height") - storeyH * (has("storeys") ? get("storeys") : 1);
                const double v = std::atan2(rise, get("span") / 2) * 180 / kPi;
                const double lo = std::atan2(get("ridge_height") - (storeyKnown ? storeyH : 3300) * (has("storeys") ? get("storeys") : 1), get("span") / 2) * 180 / kPi;
                const double hi = std::atan2(get("ridge_height") - (storeyKnown ? storeyH : 2700) * (has("storeys") ? get("storeys") : 1), get("span") / 2) * 180 / kPi;
                if (rise > 0) plain(v, std::min(lo, hi), std::max(lo, hi), "from ridge_height and span with the wall guessed at " +
                                                                        std::to_string(int(storeyH)) + " a storey", check);
                else plain(35, 25, 45, "common pitched roofs are 25-45 deg, most often 30-40 (the ridge given is too low for a guessed wall)", check);
            } else {
                plain(35, 25, 45, "common pitched roofs are 25-45 deg, most often 30-40", check);
            }
        } else if (name == "wall_height") {
            const std::string check = "the eaves line (where the roof meets the wall) at a corner or a gable end, measured with "
                                      "reference_image op=measure; or a door (about 2100) beside it as the scale";
            if (has("ridge_height") && has("span") && has("roof_pitch")) {
                const double v = get("ridge_height") - get("span") / 2 * tanDeg(get("roof_pitch"));
                plain(v, v, v, "worked out: ridge_height - span / 2 * tan(roof_pitch)", "");
                h.guess = false;
            } else if (has("storeys") && storeyKnown) {
                const double v = get("storeys") * storeyH;
                plain(v, v, v, "worked out: storeys * storey_height", "");
                h.guess = false;
            } else if (has("ridge_height") && has("span")) {
                const double v = get("ridge_height") - get("span") / 2 * tanDeg(35);
                plain(v, get("ridge_height") - get("span") / 2 * tanDeg(45), get("ridge_height") - get("span") / 2 * tanDeg(25),
                      "from ridge_height and span with the roof pitch guessed at 35 deg (range: pitch 45 to 25)", check);
            } else if (has("storeys")) {
                plain(get("storeys") * 3000, get("storeys") * 2700, get("storeys") * 3300, "storeys * a common 2700-3300 a storey", check);
            } else {
                plain(3000, 2700, 3300, "one storey: 2700-3300 is common", check);
            }
        } else if (name == "ridge_height") {
            const std::string check = "the ridge's top against a known height (the eaves, a door) with reference_image op=measure";
            const double wall = has("wall_height") ? get("wall_height") : storeyH * (has("storeys") ? get("storeys") : 1);
            const bool wallKnown = has("wall_height") || (has("storeys") && storeyKnown);
            if (has("span") && has("roof_pitch") && wallKnown) {
                const double v = wall + get("span") / 2 * tanDeg(get("roof_pitch"));
                plain(v, v, v, "worked out: wall_height + span / 2 * tan(roof_pitch)", "");
                h.guess = false;
            } else if (has("span")) {
                const double pitch = has("roof_pitch") ? get("roof_pitch") : 35;
                plain(wall + get("span") / 2 * tanDeg(pitch), wall + get("span") / 2 * tanDeg(has("roof_pitch") ? pitch : 25),
                      wall + get("span") / 2 * tanDeg(has("roof_pitch") ? pitch : 45),
                      std::string("wall_height") + (wallKnown ? "" : " (guessed)") + " + span / 2 * tan(" +
                          (has("roof_pitch") ? "roof_pitch" : "a guessed 35 deg") + ")",
                      check);
            } else {
                h.how = "give span (the gable's width) at least: a ridge height follows from the span and the pitch";
            }
        } else if (name == "depth") {
            if (has("width")) plain(get("width"), 0.5 * get("width"), get("width"), "a square plan (the seen width); 0.5-1 x the width is usual", "");
            else h.how = "give width (the seen side): the depth is guessed from it";
            h.check = "any edge running away from the camera on the ground (or a top edge), measured with reference_image op=measure "
                      "plane=\"z=0\" (or the top's height): then it is not a guess";
        } else if (name == "overhang") {
            plain(500, 300, 800, "eaves usually stick out 300-800 past the wall", "the roof's edge against the wall's corner below it, op=measure on the wall's plane");
        } else if (name == "storey_height") {
            plain(3000, 2700, 3600, "floor to floor: 2700-3300 for homes, up to 3600-4000 for offices", "count the windows' rows; op=measure between two sills");
        } else if (name == "wall_thickness") {
            plain(250, 150, 400, "outer walls are 150-400 thick", "a window's or door's reveal");
        } else if (name == "slab_thickness") {
            plain(200, 150, 300, "slabs are 150-300 thick", "the band between two storeys' glass");
        } else if (name == "parapet_height") {
            plain(1000, 900, 1200, "a parapet guards a roof: 900-1200", "");
        } else if (name == "door_height") {
            plain(2100, 2000, 2400, "doors are 2000-2400 high", "");
        } else if (name == "door_width") {
            plain(900, 800, 1000, "single doors are 800-1000 wide", "");
        } else if (name == "window_sill") {
            plain(900, 800, 1100, "sills are 800-1100 above the floor", "");
        } else if (name == "stair_riser") {
            plain(175, 150, 190, "a step rises 150-190", "count the steps over a known height");
        } else if (name == "stair_tread") {
            plain(280, 250, 300, "a step's going is 250-300", "");
        } else if (name == "table_height") {
            plain(740, 720, 760, "a table top is 720-760 high", "");
        } else if (name == "seat_height") {
            plain(450, 420, 480, "a seat is 420-480 high", "");
        } else {
            h.how = "not a size op=guess knows";
        }
        out.push_back(std::move(h));
    }
    return out;
}

}  // namespace dn

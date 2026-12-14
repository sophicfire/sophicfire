// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39G1 (docs/commands/batch39_plan.md): reading the object's outline on a reference image. Here the core's side on
// images drawn here: a backdrop of two colours (a viewport's background and its grid's floor) with grid lines; a body
// whose lit side is close to the backdrop, with a dark seam line on it, and a red axis line touching it. The seam must
// not be read as its outline, the axis not taken into its box; two silhouettes compared (intersection over union and
// the largest deviation) get worse in order for the same, a slightly changed and a differently shaped one. The MCP side
// is tested live on DNURBS's own renders (tests/mcp/test_batch39g1_live.py).
#include <cmath>
#include <vector>

#include "core/ImageMeasure.h"
#include "core/ImageSilhouette.h"
#include "testing.h"

namespace {

constexpr std::uint32_t kSky = 0x9ea3aa, kFloor = 0x969ba2, kGridLine = 0x8a9096, kSeam = 0x202020, kRed = 0xd95f40;

std::uint32_t rgb(int r, int g, int b) { return std::uint32_t(r) << 16 | std::uint32_t(g) << 8 | std::uint32_t(b); }

// 400 x 300: the sky above y=180, the grid's floor below, grid lines every 20 px on the floor (1 px), crossing the border.
dn::RgbImage backdrop39g1()
{
    dn::RgbImage img;
    img.width = 400, img.height = 300;
    img.pixels.assign(size_t(img.width) * size_t(img.height), kSky);
    for (int y = 180; y < img.height; ++y)
        for (int x = 0; x < img.width; ++x) img.pixels[size_t(y) * 400 + size_t(x)] = (x % 20 == 10 || y % 20 == 10) ? kGridLine : kFloor;
    return img;
}

void put(dn::RgbImage& img, int x, int y, std::uint32_t c)
{
    if (x >= 0 && y >= 0 && x < img.width && y < img.height) img.pixels[size_t(y) * size_t(img.width) + size_t(x)] = c;
}

// A revolved body seen from the side: x from 140 to 260 (its middle 200), y 60..240, shaded from a lit left (close
// to the sky: 30 or so apart) to a dark right; a seam line 2 px wide at x 170, 1 px outlines top and bottom.
void body39g1(dn::RgbImage& img, int left = 140, int right = 260, int top = 60, int bottom = 240)
{
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x) {
            const double f = double(x - left) / double(right - left);  // 0 lit .. 1 dark
            const int v = int(std::lround(180 - 90 * f));
            put(img, x, y, rgb(v + 4, v + 6, v + 8));
        }
    const int seam = left + (right - left) / 4;
    for (int y = top; y < bottom; ++y) put(img, seam, y, kSeam), put(img, seam + 1, y, kSeam);
    for (int x = left; x < right; ++x) put(img, x, top, kSeam), put(img, x, bottom - 1, kSeam);
}

// The red X axis: 3 px thick from the body's bottom right out to the image's right border.
void axis39g1(dn::RgbImage& img)
{
    for (int x = 255; x < 400; ++x) {
        const int y = 230 + (x - 255) / 3;
        for (int d = -1; d <= 1; ++d) put(img, x, y + d, kRed);
    }
}

std::vector<unsigned char> rectMask(int w, int h, int l, int t, int r, int b)
{
    std::vector<unsigned char> m(size_t(w) * size_t(h), 0);
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x) m[size_t(y) * size_t(w) + size_t(x)] = 1;
    return m;
}

std::vector<unsigned char> discMask(int w, int h, double cx, double cy, double rx, double ry)
{
    std::vector<unsigned char> m(size_t(w) * size_t(h), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5 - cx) / rx, v = (y + 0.5 - cy) / ry;
            m[size_t(y) * size_t(w) + size_t(x)] = u * u + v * v <= 1;
        }
    return m;
}

}  // namespace

// The backdrop's colours: the sky and the floor, not the grid lines crossing the border.
TEST(batch39g1_backdrop_colours)
{
    const dn::RgbImage img = backdrop39g1();
    const auto bd = dn::backdropColours(img);
    bool sky = false, floor = false, line = false;
    for (const auto& c : bd) {
        sky |= c.colour == kSky, floor |= c.colour == kFloor, line |= c.colour == kGridLine;
        CHECK(c.spread < 1);
    }
    CHECK(sky && floor && !line);
    CHECK(dn::backdropDistance(bd, kFloor) <= 0 && dn::backdropDistance(bd, kSky) <= 0);
    CHECK(dn::backdropDistance(bd, rgb(184, 186, 188)) > 9);  // the lit side: a little apart
}

// A lit side close to the backdrop: the one-colour test reads the seam as the left edge; the object mask reads the
// body's own edge on both sides, with the axis line left out of its box.
TEST(batch39g1_seam_is_not_the_outline)
{
    dn::RgbImage img = backdrop39g1();
    body39g1(img);
    axis39g1(img);
    const int row = 150;

    // Before (39B1's reading): the one background colour, its tolerance widened by the floor and the grid lines.
    const dn::ImageBackground bg = dn::imageBackground(img);
    const auto old = dn::mergeSpans(dn::foregroundSpans(img, bg, ON_2dPoint(0, row + 0.5), ON_2dPoint(400, row + 0.5)), 3.0);
    CHECK(!old.empty() && old.front().from > 160);  // the seam at 170, not the body's edge at 140

    // Now: both edges of the body.
    const dn::ObjectMask m = dn::objectMask(img);
    CHECK(!m.empty());
    const auto spans = dn::mergeSpans(dn::maskSpans(m, ON_2dPoint(0, row + 0.5), ON_2dPoint(400, row + 0.5), 2.5), 3.0);
    CHECK(spans.size() == 1);
    CHECK(!spans.empty() && std::fabs(spans.front().from - 140) <= 1 && std::fabs(spans.back().to - 260) <= 1);
    // Its box: the body's, not out to the axis line's end (x 399) nor down to it (y 278).
    CHECK(std::fabs(m.box.left - 140) <= 1 && std::fabs(m.box.right - 260) <= 1);
    CHECK(std::fabs(m.box.top - 60) <= 1 && std::fabs(m.box.bottom - 240) <= 1);
    CHECK(m.thinDropped > 100);  // the axis line
    CHECK(m.nearBackdrop > 0);   // the lit side, which the one-colour test missed
    // Both sides agree, at every height of the body.
    bool same = true;
    for (int y = 70; y < 230; y += 10) {
        const auto s = dn::maskSpans(m, ON_2dPoint(0, y + 0.5), ON_2dPoint(400, y + 0.5));
        same = same && !s.empty() && std::fabs((200 - s.front().from) - (s.back().to - 200)) <= 2;
    }
    CHECK(same);

    // A box clipped round it reads the same; a line drawing (only thin lines differ) is kept and filled.
    const dn::ObjectMask c = dn::objectMask(img, dn::PixelBox{100, 30, 300, 270});
    CHECK(std::fabs(c.box.left - 140) <= 1 && std::fabs(c.box.right - 260) <= 1);
    dn::RgbImage drawing;
    drawing.width = 200, drawing.height = 200;
    drawing.pixels.assign(200 * 200, 0xffffff);
    for (int i = 50; i < 150; ++i) put(drawing, i, 50, 0), put(drawing, i, 149, 0), put(drawing, 50, i, 0), put(drawing, 149, i, 0);
    const dn::ObjectMask d = dn::objectMask(drawing);
    CHECK(d.lineDrawing && d.pixels >= 99 * 99 && std::fabs(d.box.left - 50) <= 0.5 && std::fabs(d.box.right - 150) <= 0.5);
    // A ring's real hole stays open.
    dn::RgbImage ring;
    ring.width = 200, ring.height = 200;
    ring.pixels.assign(200 * 200, 0xffffff);
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 200; ++x) {
            const double r = std::hypot(x + 0.5 - 100, y + 0.5 - 100);
            if (r < 80 && r > 40) put(ring, x, y, 0x404040);
        }
    const dn::ObjectMask rm = dn::objectMask(ring);
    CHECK(!rm.at(100, 100) && rm.at(100, 30));
}

// Two silhouettes compared: the same, 10% larger, another shape: worse in that order; the largest deviation where
// they differ.
TEST(batch39g1_outline_match)
{
    const int w = 300, h = 300;
    const auto a = discMask(w, h, 150, 150, 60, 100);
    const auto same = dn::compareOutlines(a, a, w, h);
    CHECK(same.ok && same.iou == 1 && same.worst == 0 && same.meanOff == 0);
    const auto bigger = dn::compareOutlines(discMask(w, h, 150, 150, 66, 110), a, w, h);
    const auto other = dn::compareOutlines(rectMask(w, h, 90, 50, 210, 250), a, w, h);
    CHECK(bigger.ok && other.ok);
    CHECK(bigger.iou < 0.9 && bigger.iou > 0.75);
    CHECK(other.iou < bigger.iou);
    CHECK(bigger.worst > 8 && bigger.worst < 12 && !bigger.worstImageBeyond);  // the model 10 beyond, at its top or bottom
    CHECK(std::fabs(bigger.worstAt.y - 150) > 60);  // towards its top or bottom
    CHECK(other.worst > bigger.worst);  // the box's corners
    CHECK(other.worstAt.x < 110 || other.worstAt.x > 190);
    // The image beyond a smaller model.
    const auto smaller = dn::compareOutlines(discMask(w, h, 150, 150, 54, 90), a, w, h);
    CHECK(smaller.worstImageBeyond && smaller.onlyImage > 0 && smaller.onlyModel == 0);
    // Nothing to compare.
    CHECK(!dn::compareOutlines(std::vector<unsigned char>(size_t(w) * h, 0), a, w, h).ok);

    // Triangles drawn on a mask: two halves of a square, its area.
    std::vector<unsigned char> m(100 * 100, 0);
    dn::fillMaskTriangle(m, 100, 100, ON_2dPoint(10, 10), ON_2dPoint(60, 10), ON_2dPoint(60, 60));
    dn::fillMaskTriangle(m, 100, 100, ON_2dPoint(10, 10), ON_2dPoint(60, 60), ON_2dPoint(10, 60));
    int n = 0;
    for (unsigned char c : m) n += c;
    CHECK(n >= 2500 && n <= 2600);
}

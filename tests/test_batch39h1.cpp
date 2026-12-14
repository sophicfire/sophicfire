// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39H1 (docs/commands/batch39_plan.md): reading the image before modelling. The core's side on images drawn
// here (a grey backdrop, bodies with dark outline lines 2 px wide centred on their true edges, as DNURBS draws them):
// widths across an axis with the line's width taken off, an edge found near a point, an ellipse held on an axis, a
// circle on a model axis fitted through a pinhole camera, and where two silhouettes differ piece by piece. The MCP
// side is tested live on DNURBS's own renders (tests/mcp/test_batch39h1_live.py).
#include <cmath>
#include <vector>

#include "core/ImageMeasure.h"
#include "core/ImageSilhouette.h"
#include "testing.h"

namespace {

constexpr std::uint32_t kBack = 0xa3a3a3, kLine = 0x000000, kFace = 0xb8b8b8;

dn::RgbImage blank39h1(int w = 400, int h = 300)
{
    dn::RgbImage img;
    img.width = w, img.height = h;
    img.pixels.assign(size_t(w) * size_t(h), kBack);
    return img;
}

void put(dn::RgbImage& img, int x, int y, std::uint32_t c)
{
    if (x >= 0 && y >= 0 && x < img.width && y < img.height) img.pixels[size_t(y) * size_t(img.width) + size_t(x)] = c;
}

// A body between left(y) and right(y) (true edges, pixel boundaries) for y in [top, bottom): faces lit, a 2 px line
// centred on each side edge (the pixels either side of it) and along the top and bottom.
template <class L, class R>
void body39h1(dn::RgbImage& img, int top, int bottom, const L& left, const R& right)
{
    for (int y = top; y < bottom; ++y) {
        const int l = left(y), r = right(y);
        for (int x = l; x < r; ++x) put(img, x, y, kFace);
        put(img, l - 1, y, kLine), put(img, l, y, kLine), put(img, r - 1, y, kLine), put(img, r, y, kLine);
    }
    for (int x = left(top); x < right(top); ++x) put(img, x, top - 1, kLine), put(img, x, top, kLine);
    for (int x = left(bottom - 1); x < right(bottom - 1); ++x) put(img, x, bottom - 1, kLine), put(img, x, bottom, kLine);
}

}  // namespace

TEST(batch39h1_thin_rod_width_less_its_lines)
{
    dn::RgbImage img = blank39h1();
    body39h1(img, 40, 260, [](int) { return 100; }, [](int) { return 116; });  // a rod 16 px across
    body39h1(img, 40, 260, [](int) { return 200; }, [](int) { return 208; });  // and one 8 px across
    const dn::ObjectMask m = dn::objectMask(img, dn::PixelBox{80, 20, 140, 280});
    CHECK(!m.empty());
    const double back = dn::backdropLuma(img);
    const auto w = dn::widthsAcross(img, m, ON_2dPoint(108, 260), ON_2dVector(0, -1), {50, 100, 150}, back);
    CHECK(w.size() == 3);
    for (const auto& x : w) {
        CHECK(x.found && x.pieces == 1);
        CHECK(std::fabs(x.rawWidth - 18) <= 1);    // the mask: the lines' outer halves too
        CHECK(std::fabs(x.width - 16) <= 0.35);    // the lines' middles
        CHECK(x.lineLeft > 1.5 && x.lineLeft < 2.6 && x.lineRight > 1.5 && x.lineRight < 2.6);
        CHECK(x.err > 0 && x.err < 1);
        CHECK(std::fabs(x.centreOff) <= 0.5);
    }
    const dn::ObjectMask m8 = dn::objectMask(img, dn::PixelBox{180, 20, 230, 280});
    const auto w8 = dn::widthsAcross(img, m8, ON_2dPoint(204, 260), ON_2dVector(0, -1), {100}, back);
    CHECK(w8.size() == 1 && std::fabs(w8[0].width - 8) <= 0.35);  // raw 10: 25% too wide before
    CHECK(std::fabs(w8[0].rawWidth - 10) <= 1);
    // Without the correction: the mask's edges.
    const auto raw = dn::widthsAcross(img, m8, ON_2dPoint(204, 260), ON_2dVector(0, -1), {100}, back, false);
    CHECK(raw.size() == 1 && raw[0].width == raw[0].rawWidth);
}

TEST(batch39h1_widths_of_a_tapered_body)
{
    dn::RgbImage img = blank39h1();
    // A body 160 px across at the bottom (y 259), 80 at the top (y 60), centred on x 200.
    auto half = [](int y) { return int(std::lround(40 + 40.0 * (y - 60) / 199.0)); };
    body39h1(img, 60, 260, [&](int y) { return 200 - half(y); }, [&](int y) { return 200 + half(y); });
    const dn::ObjectMask m = dn::objectMask(img);
    const auto ext = dn::maskExtentAlong(m, ON_2dPoint(200, 0), ON_2dVector(0, -1));
    CHECK(std::fabs(-ext.first - 261) <= 1.5 && std::fabs(-ext.second - 59) <= 1.5);  // the lines' outer halves at both ends
    const double base = -ext.first;
    const auto w = dn::widthsAcross(img, m, ON_2dPoint(200, base), ON_2dVector(0, -1), {20, 100, 180}, dn::backdropLuma(img));
    for (const auto& x : w) {
        const int y = int(std::floor(base - x.at));
        CHECK(x.found && std::fabs(x.width - 2 * half(y)) <= 1.0);
        CHECK(std::fabs(x.centreOff) <= 0.6);
    }
}

TEST(batch39h1_snap_to_the_nearest_edge)
{
    dn::RgbImage img = blank39h1();
    body39h1(img, 100, 200, [](int) { return 100; }, [](int) { return 300; });  // lines centred on y 100 and y 200
    const double back = dn::backdropLuma(img);
    // A point 3 px below the top line, looking up and down: the line's middle (y 100).
    const auto e = dn::snapEdge(img, ON_2dPoint(150, 103.5), ON_2dVector(0, 1), 6, back);
    CHECK(e && e->line && std::fabs(103.5 + e->at - 100) <= 0.3);
    const auto f = dn::snapEdge(img, ON_2dPoint(150, 196), ON_2dVector(0, 1), 6, back);
    CHECK(f && f->line && std::fabs(196 + f->at - 200) <= 0.3);
    // A plain step (no line): the step.
    dn::RgbImage step = blank39h1();
    for (int y = 0; y < 300; ++y)
        for (int x = 210; x < 400; ++x) put(step, x, y, 0x505050);
    const auto g = dn::snapEdge(step, ON_2dPoint(205, 150), ON_2dVector(1, 0), 8, dn::backdropLuma(step));
    CHECK(g && !g->line && std::fabs(205 + g->at - 210) <= 0.5);
    // Nothing near.
    CHECK(!dn::snapEdge(blank39h1(), ON_2dPoint(50, 50), ON_2dVector(1, 0), 6, back));
}

TEST(batch39h1_ellipse_centre_on_an_axis)
{
    // The upper half of an ellipse centred on (200, 150), a 80 x 30, level, with a little noise and a straight side.
    std::vector<ON_2dPoint> pts;
    for (int i = 0; i <= 120; ++i) {
        const double t = ON_PI + ON_PI * i / 120.0;
        pts.emplace_back(200 + 80 * std::cos(t) + 0.3 * std::sin(7.0 * i), 150 + 30 * std::sin(t) + 0.3 * std::cos(5.0 * i));
    }
    for (int i = 0; i < 20; ++i) pts.emplace_back(120, 150 + i * 3);  // a body's straight side below the rim
    double along = 0, rms = 0;
    int used = 0;
    // The axis: x = 200, from (200, 280) upward.
    const auto e = dn::fitEllipseCentreOn(pts, ON_2dPoint(200, 280), ON_2dVector(0, -1), &along, &rms, &used, 0.6);
    CHECK(e.has_value());
    if (!e) return;
    CHECK(std::fabs(e->cx - 200) < 1e-6);  // on the axis exactly
    CHECK(std::fabs(e->cy - 150) <= 1.0);
    CHECK(std::fabs(along - 130) <= 1.0);
    CHECK(std::fabs(e->a - 80) <= 1.5 && std::fabs(e->b - 30) <= 1.5);
    CHECK(used >= 110 && rms < 1);
}

TEST(batch39h1_circle_on_a_model_axis)
{
    // A pinhole camera looking at the origin from (0, -300, 200) (y toward the scene), 800 px focal, 400 x 300 image.
    const ON_3dPoint eye(0, -300, 200);
    ON_3dVector fwd = ON_3dPoint(0, 0, 40) - eye;
    fwd.Unitize();
    ON_3dVector right = ON_CrossProduct(fwd, ON_3dVector(0, 0, 1));
    right.Unitize();
    const ON_3dVector up = ON_CrossProduct(right, fwd);
    auto project = [=](const ON_3dPoint& p) {
        const ON_3dVector d = p - eye;
        const double z = d * fwd;
        if (z <= 1e-9) return ON_2dPoint(NAN, NAN);
        return ON_2dPoint(200 + 800 * (d * right) / z, 150 - 800 * (d * up) / z);
    };
    // A rim: radius 25 at z 60; only its far half seen (a bowl's rim from above), its points on the image.
    std::vector<ON_2dPoint> pts;
    for (int i = 0; i <= 90; ++i) {
        const double t = ON_PI * i / 90.0;
        pts.push_back(project(ON_3dPoint(25 * std::cos(t), 25 * std::sin(t), 60)));
    }
    const auto c = dn::fitCircleOnAxis(pts, project, ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1));
    CHECK(c.has_value());
    if (!c) return;
    CHECK(std::fabs(c->h - 60) <= 0.6);  // 1%
    CHECK(std::fabs(c->r - 25) <= 0.5);
    CHECK(c->rms < 0.3);
}

TEST(batch39h1_mismatch_regions)
{
    const int w = 200, h = 120;
    std::vector<unsigned char> model(size_t(w) * h, 0), image(size_t(w) * h, 0);
    auto fill = [&](std::vector<unsigned char>& m, int x0, int y0, int x1, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) m[size_t(y) * w + size_t(x)] = 1;
    };
    // A body 60..140 with wings: the image's left wing reaches 20 px further (to 10), its right wing as the model's;
    // the model has a fin on top that the image lacks; both outlines one pixel apart everywhere else (a line's width).
    fill(model, 60, 20, 140, 100), fill(model, 30, 50, 60, 70), fill(model, 140, 50, 180, 70), fill(model, 95, 8, 105, 20);
    fill(image, 59, 19, 141, 101), fill(image, 10, 49, 60, 71), fill(image, 140, 49, 181, 71);
    const auto r = dn::mismatchRegions(model, image, w, h);
    CHECK(r.size() == 2);
    if (r.size() < 2) return;
    CHECK(r[0].imageOnly && std::fabs(r[0].box.left - 10) <= 0.5 && std::fabs(r[0].box.right - 30) <= 1.5);
    CHECK(std::fabs(r[0].reach - 20) <= 1.5);
    CHECK(!r[1].imageOnly && std::fabs(r[1].box.left - 95) <= 0.5 && std::fabs(r[1].box.top - 8) <= 0.5);
    CHECK(r[0].pixels > r[1].pixels);
    const auto d = dn::distanceToMask(model, w, h);
    CHECK(d.size() == size_t(w) * h && d[size_t(60) * w + 20] >= 9.5 && d[size_t(60) * w + 20] <= 10.5);
}

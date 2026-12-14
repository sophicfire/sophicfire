// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39B1 (docs/commands/batch39_plan.md): measuring on a reference image. Here the core's side: an image fitted into
// a view and back, its background and the object's silhouette along a line and in a box (thin grid lines left out),
// units per pixel from a known length, sizes the image hides (guessed, or worked out from known ones), and the model's
// silhouette along a line of the view and its cut by a plane. The MCP side is tested live (tests/mcp/test_batch39b1_live.py).
#include <cmath>
#include <memory>
#include <string>

#include "core/Document.h"
#include "core/ImageMeasure.h"
#include "core/ViewProportions.h"
#include "testing.h"

namespace {

bool near39(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

dn::ObjectId box39(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    doc.beginUndo("Box");
    const dn::ObjectId id = doc.add(*b);
    doc.endUndo();
    return id;
}

// A grey image 200 x 100 with a dark rectangle x 50..149, y 20..79 and a one-pixel grid line across at y 90 and down
// at x 10.
dn::RgbImage picture()
{
    dn::RgbImage img;
    img.width = 200, img.height = 100;
    img.pixels.assign(size_t(img.width) * size_t(img.height), 0xa0a3a8);
    for (int y = 20; y < 80; ++y)
        for (int x = 50; x < 150; ++x) img.pixels[size_t(y) * 200 + size_t(x)] = 0x303030;
    for (int x = 0; x < 200; ++x) img.pixels[size_t(90) * 200 + size_t(x)] = 0x707070;
    for (int y = 0; y < 100; ++y) img.pixels[size_t(y) * 200 + 10] = 0x707070;
    return img;
}

}  // namespace

// The image fitted into a view: a 200 x 100 image in an 800 x 600 view is drawn 4 times larger, 100 px down.
TEST(batch39b1_image_fit)
{
    const dn::ImageFit f = dn::ImageFit::of(200, 100, 800, 600);
    CHECK(near39(f.scale, 4, 1e-9) && near39(f.x0, 0, 1e-9) && near39(f.y0, 100, 1e-9));
    const ON_2dPoint v = f.toView(ON_2dPoint(50, 20));
    CHECK(near39(v.x, 200, 1e-9) && near39(v.y, 180, 1e-9));
    const ON_2dPoint back = f.toImage(v);
    CHECK(near39(back.x, 50, 1e-9) && near39(back.y, 20, 1e-9));
    CHECK(near39(*dn::unitsPerPixel(ON_2dPoint(0, 0), ON_2dPoint(30, 40), 1000), 20, 1e-9));
    CHECK(!dn::unitsPerPixel(ON_2dPoint(1, 1), ON_2dPoint(1, 1), 10));
}

// The background is the border's colour; the dark rectangle is found along a row and as a box, the grid lines not.
TEST(batch39b1_silhouette_in_the_image)
{
    const dn::RgbImage img = picture();
    const dn::ImageBackground bg = dn::imageBackground(img);
    CHECK(bg.colour == 0xa0a3a8 && bg.share > 0.9);
    CHECK(dn::isForeground(img, bg, 60, 30) && !dn::isForeground(img, bg, 30, 30));
    // Along row 50 from x 0: the rectangle 50..150 (the grid line at x 10 is one pixel: left out).
    const auto runs = dn::foregroundSpans(img, bg, ON_2dPoint(0, 50.5), ON_2dPoint(199, 50.5));
    CHECK(runs.size() == 1);
    CHECK(runs.size() == 1 && near39(runs[0].from, 50, 0.6) && near39(runs[0].to, 150, 0.6));
    // Clipped to x 0..100: only half of it.
    const auto half = dn::foregroundSpans(img, bg, ON_2dPoint(0, 50.5), ON_2dPoint(199, 50.5), dn::PixelBox{0, 0, 100, 100});
    CHECK(half.size() == 1 && near39(half[0].to, 100.5, 0.6));
    // The box round it, inside the object's neighbourhood (a grid line right across the image would count otherwise).
    const auto box = dn::foregroundBox(img, bg, dn::PixelBox{30, 5, 170, 85});
    CHECK(box && near39(box->left, 50, 0.01) && near39(box->right, 150, 0.01) && near39(box->top, 20, 0.01) && near39(box->bottom, 80, 0.01));
    // Spans merged across small gaps.
    const auto merged = dn::mergeSpans({{0, 10}, {11.5, 20}, {40, 50}}, 2);
    CHECK(merged.size() == 2 && near39(merged[0].to, 20, 1e-9));
}

// Sizes the image hides: worked out from known ones (not a guess), else common proportions marked as guesses.
TEST(batch39b1_hidden_sizes)
{
    // A gable 7000 wide, the ridge at 5870, the wall 3000: the pitch is atan(2870 / 3500) = 39.35 deg, worked out.
    auto worked = dn::guessHiddenSizes({"roof_pitch"}, {{"span", 7000}, {"ridge_height", 5870}, {"wall_height", 3000}});
    CHECK(worked.size() == 1 && !worked[0].guess && worked[0].angle && near39(worked[0].value, 39.35, 0.05));
    // Without the wall: a guess, the wall taken as one 3000 storey, with a range.
    auto guessed = dn::guessHiddenSizes({"roof_pitch", "wall_height"}, {{"span", 7000}, {"ridge_height", 5870}});
    CHECK(guessed.size() == 2 && guessed[0].guess && near39(guessed[0].value, 39.35, 0.05) && guessed[0].low < guessed[0].value &&
          guessed[0].high > guessed[0].value);
    // The wall from the ridge and a guessed 35 deg: 5870 - 3500 tan 35 = 3419.
    CHECK(guessed[1].guess && near39(guessed[1].value, 5870 - 3500 * std::tan(35 * M_PI / 180), 1) && !guessed[1].check.empty());
    // The wall worked out from the ridge, the span and a known pitch.
    auto wall = dn::guessHiddenSizes({"wall_height"}, {{"span", 7000}, {"ridge_height", 5870}, {"roof_pitch", 35}});
    CHECK(!wall[0].guess && near39(wall[0].value, 3419.3, 1));
    // Nothing known: plain common values; a name it does not know says so.
    auto plain = dn::guessHiddenSizes({"overhang", "depth", "nonsense"}, {{"width", 10000}});
    CHECK(plain[0].guess && near39(plain[0].value, 500, 1e-9) && plain[1].guess && near39(plain[1].value, 10000, 1e-9));
    CHECK(plain[2].value == 0 && plain[2].how.find("not a size") != std::string::npos);
    // A size given is given back as is.
    auto given = dn::guessHiddenSizes({"overhang"}, {{"overhang", 300}});
    CHECK(!given[0].guess && near39(given[0].value, 300, 1e-9));
    CHECK(dn::hiddenSizeNames().size() >= 10);
}

// The model's silhouette along a line of a Front view (2 px a unit, origin at pixel 100, 500) and its cut by a plane.
TEST(batch39b1_model_silhouette_and_cut)
{
    dn::Document doc;
    // A box 100 wide (x 0..100), 50 deep, 200 high; a second one x 150..200, 100 high.
    const dn::ObjectId a = box39(doc, 0, 0, 0, 100, 50, 200);
    const dn::ObjectId b = box39(doc, 150, 0, 0, 200, 50, 100);
    const dn::Projector front = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 2 * p.x, 500 - 2 * p.z); };
    // At z 50 (pixel row 400): x 0..100 and 150..200 -> pixels 100..300 and 400..500.
    const auto low = dn::silhouetteSpans(doc, front, {a, b}, ON_2dPoint(0, 400), ON_2dPoint(800, 400));
    CHECK(low.size() == 2);
    CHECK(low.size() == 2 && near39(low[0].from, 100, 0.01) && near39(low[0].to, 300, 0.01) && near39(low[1].from, 400, 0.01) &&
          near39(low[1].to, 500, 0.01));
    // At z 150 (row 200): only the tall box.
    const auto high = dn::silhouetteSpans(doc, front, {a, b}, ON_2dPoint(0, 200), ON_2dPoint(800, 200));
    CHECK(high.size() == 1 && near39(high[0].to, 300, 0.01));
    // Above everything: nothing.
    CHECK(dn::silhouetteSpans(doc, front, {a, b}, ON_2dPoint(0, 50), ON_2dPoint(800, 50)).empty());
    // The cut at z 150: the tall box's 100 x 50.
    const auto cut = dn::sectionBox(doc, {a, b}, ON_Plane(ON_3dPoint(0, 0, 150), ON_3dVector(0, 0, 1)));
    CHECK(cut && near39(cut->m_max.x - cut->m_min.x, 100, 1e-6) && near39(cut->m_max.y - cut->m_min.y, 50, 1e-6));
    CHECK(!dn::sectionBox(doc, {a, b}, ON_Plane(ON_3dPoint(0, 0, 300), ON_3dVector(0, 0, 1))));
}
